#include "engine/midi_sync.h"

#include <algorithm>
#include <cmath>

namespace tracker::engine {

namespace {

enum Status : std::uint8_t {
    song_position = 0xF2,
    timing_clock = 0xF8,
    start_song = 0xFA,
    continue_song = 0xFB,
    stop_song = 0xFC,
};

constexpr double second = 1.0e9;
constexpr std::int64_t timeout = 1'000'000'000; ///< The clock has stopped after that.
constexpr double shortest_interval = 60 * second / (24 * 1000.0); ///< 1000 BPM.
constexpr double longest_interval = 60 * second / (24 * 10.0);    ///< 10 BPM.
constexpr std::size_t fewest_intervals = 3;                       ///< For a first guess.
constexpr std::size_t recent_intervals = 4;
constexpr double tempo_jump = 0.2; ///< So much faster or slower is another tempo, not jitter.
constexpr std::int64_t ticks_per_position = 6; ///< The song position counts sixteenths.
constexpr std::int32_t data_max = 127;

// The times of clocks and blocks jitter by some milliseconds, so the song only drifts towards the
// other device. With these two, it gets there without going past.
constexpr double smoothing_time = 0.5 * second;
constexpr double correction_time = 2.0 * second;
constexpr double max_correction = 0.05;

} // namespace

bool MidiSync::handle(const MidiMessage& message, const MidiMap::Sync& sync, bool recording,
                      Engine& engine) noexcept {
    const bool busy = recording && engine.playing();
    switch (message.bytes[0]) {
    case timing_clock:
        clock(message.time);
        return false;
    case start_song:
        if (!sync.transport || busy) {
            return false;
        }
        position_.reset();
        return start(engine.sequencer().line_after(0), sync, engine);
    case continue_song: {
        if (!sync.transport || engine.playing()) {
            return false;
        }
        const auto& sequencer = engine.sequencer();
        const auto line = position_
                              ? sequencer.line_after(*position_ / sequencer.first_ticks_per_line())
                              : sequencer.line_after(std::max<std::int64_t>(sequencer.line(), 0));
        position_.reset();
        return start(line, sync, engine);
    }
    case stop_song:
        if (sync.transport) {
            engine.stop();
            locked_ = false;
        }
        return false;
    case song_position: {
        const auto low = message.bytes[1];
        const auto high = message.bytes[2];
        if (!sync.position || busy || message.size != 3 || low > data_max || high > data_max) {
            return false;
        }
        const auto ticks = std::int64_t{high << 7 | low} * ticks_per_position;
        if (!engine.playing()) {
            position_ = ticks;
            return false;
        }
        const auto& sequencer = engine.sequencer();
        return start(sequencer.line_after(ticks / sequencer.first_ticks_per_line()), sync, engine);
    }
    default:
        return false;
    }
}

bool MidiSync::start(std::optional<std::int64_t> line, const MidiMap::Sync& sync,
                     Engine& engine) noexcept {
    clocks_ = 0;
    error_ = 0.0;
    locked_ = line && sync.tempo;
    if (!line) {
        engine.stop();
        return false;
    }
    if (locked_ && interval_ > 0.0) { // The clock may only run while the other device plays.
        following_ = true;
        set_tempo(1.0, engine);
    }
    engine.start(*line);
    return true;
}

void MidiSync::started_here() noexcept {
    locked_ = false;
    position_.reset();
}

void MidiSync::clock(std::int64_t time) noexcept {
    const auto time_before = [&](std::size_t clocks) {
        return times_[(next_time_ + max_times - 1 - clocks) % max_times];
    };
    if (time_count_ > 0 && (time < time_before(0) || time - time_before(0) > timeout)) {
        time_count_ = 0;
    }
    times_[next_time_] = time;
    next_time_ = (next_time_ + 1) % max_times;
    time_count_ = std::min(time_count_ + 1, max_times);
    ++clocks_;

    const auto average = [&](std::size_t intervals) {
        return static_cast<double>(time - time_before(intervals)) / static_cast<double>(intervals);
    };
    if (time_count_ <= fewest_intervals) {
        return;
    }
    auto interval = average(time_count_ - 1);
    if (time_count_ > recent_intervals) {
        const auto recent = average(recent_intervals);
        if (std::abs(recent - interval) > interval * tempo_jump) {
            time_count_ = recent_intervals + 1; // Forget the tempo before.
            interval = recent;
        }
    }
    if (interval >= shortest_interval && interval <= longest_interval) {
        interval_ = interval;
    }
}

bool MidiSync::heard_lately(std::int64_t now) const noexcept {
    return time_count_ > 0 && now - times_[(next_time_ + max_times - 1) % max_times] <= timeout;
}

void MidiSync::update(std::int64_t now, const MidiMap::Sync& sync, Engine& engine) noexcept {
    const auto passed = static_cast<double>(std::max<std::int64_t>(now - updated_, 0));
    updated_ = now;
    const bool heard = heard_lately(now);
    if (!sync.tempo || interval_ <= 0.0 || (!heard && !engine.playing())) {
        if (following_) {
            engine.set_tick_length(std::nullopt);
        }
        following_ = false;
        locked_ = locked_ && sync.tempo; // The first clocks may be on their way.
        return;
    }
    if (!heard) {
        return; // A clock that stops during the song leaves it at the last tempo.
    }
    following_ = true;
    double speed = 1.0;
    if (locked_ && clocks_ > 0 && engine.playing()) {
        // The first clock after the start is where the song begins.
        const auto last = times_[(next_time_ + max_times - 1) % max_times];
        const auto expected =
            static_cast<double>(clocks_ - 1) + static_cast<double>(now - last) / interval_;
        const auto error = expected - engine.ticks_since_start();
        error_ += (error - error_) * std::min(passed / smoothing_time, 1.0);
        speed += std::clamp(error_ * interval_ / correction_time, -max_correction, max_correction);
    }
    set_tempo(speed, engine);
}

void MidiSync::set_tempo(double speed, Engine& engine) const noexcept {
    // interval_ has limits, so this fits.
    constexpr double parts = 256.0;
    const auto frames = interval_ / second * engine.sample_rate();
    engine.set_tick_length(static_cast<std::uint32_t>(std::lround(frames * parts / speed)));
}

std::optional<std::int32_t> MidiSync::bpm() const noexcept {
    if (!following_) {
        return std::nullopt;
    }
    return static_cast<std::int32_t>(std::lround(60 * second / 24 / interval_));
}

} // namespace tracker::engine
