// Written from the user manual and the output of SunVox 2.1.4d; see docs/effect-modules.md.

#include "modules/vibrato.h"

#include <cmath>
#include <numbers>

namespace tracker::modules {

namespace {

/// Half of the longest delay, in seconds.
constexpr double full_depth = 0.02;
constexpr double whole_cycle = 4294967296.0;

/// Where automation of the frequency ends, by its unit.
constexpr std::array<std::int32_t, 7> frequency_maxima{2048, 4000, 16384, 2048, 2048, 2048, 2048};

} // namespace

constinit const std::array<ControllerInfo, Vibrato::controller_count> Vibrato::controller_info{{
    {"volume", "Volume", "", 0, 256, 256, Scaling::level, Scope::module, 1},
    {"amplitude", "Amplitude", "", 0, 256, 16, Scaling::level, Scope::module, 2},
    {.id = "frequency",
     .name = "Frequency",
     .unit = "",
     .min = 1,
     .max = frequency_maxima[0],
     .initial = 256,
     .sunvox_number = 3,
     .highest = frequency_maxima[2],
     .unit_maxima = frequency_maxima,
     .unit_controller = frequency_unit},
    {"mono", "Channels", "stereo/mono", 0, 1, 0, Scaling::numeric, Scope::module, 4},
    {"set_phase", "Set phase", "", 0, 256, 0, Scaling::level, Scope::module, 5},
    {"frequency_unit", "Frequency unit", "Hz/64, ms, Hz, tick, line, line/2, line/3", 0, 6, 0,
     Scaling::numeric, Scope::module, 6},
    {"exponential", "Exponential amplitude", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 7},
}};

void Vibrato::prepare(const PrepareInfo& info) {
    info_ = info;
    buffer_.resize(static_cast<std::uint32_t>(info.sample_rate * (2 * full_depth)) + 2);
    static_cast<void>(begin_again());
}

bool Vibrato::begin_again() noexcept {
    buffer_.clear();
    position_ = 0;
    update(0);
    restart_cycle();
    return true;
}

void Vibrato::update(std::uint32_t ramp_frames) noexcept {
    volume_.set(values_[volume], ramp_frames);
    double share = values_[amplitude] / 256.0;
    if (values_[exponential] != 0) {
        share *= share;
    }
    depth_.set(static_cast<std::int32_t>(share * full_depth * info_.sample_rate * 256.0),
               ramp_frames);
}

void Vibrato::restart_cycle() noexcept {
    phase_ = static_cast<std::uint32_t>(values_[set_phase]) << 24U; // 256 is a whole cycle.
}

double Vibrato::period(const Timing& timing) const noexcept {
    const double rate = info_.sample_rate;
    const double value = values_[frequency];
    const double tick = timing.tick_length / 256.0;
    const double line = tick * timing.ticks_per_line;
    switch (values_[frequency_unit]) {
    case 0:
        return rate * 64.0 / value;
    case 1:
        return rate * value / 1000.0;
    case 2:
        return rate / value;
    case 3:
        return tick * value;
    case 4:
        return line * value;
    case 5:
        return line * value / 2.0;
    default:
        return line * value / 3.0;
    }
}

void Vibrato::handle(const Event& event) noexcept {
    switch (event.type) {
    case EventType::controller:
        take_change(event);
        update(info_.smoothing_frames);
        if (event.controller == set_phase) {
            if (event.automation >= 0) {
                phase_ = static_cast<std::uint32_t>(event.automation) << 17U;
            } else {
                restart_cycle();
            }
        }
        break;
    case EventType::note_on:
        restart_cycle();
        break;
    case EventType::stop:
        buffer_.clear();
        restart_cycle();
        break;
    default:
        break;
    }
}

unsigned Vibrato::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) { render(segment, args.timing); });
    return 2;
}

void Vibrato::render(const Segment& segment, const Timing& timing) noexcept {
    const auto buffer = buffer_.open();
    const std::uint32_t size = buffer_.size();
    const auto step =
        static_cast<std::uint32_t>(std::min(whole_cycle / period(timing), whole_cycle - 1.0));
    const std::size_t channels = values_[mono] != 0 ? 1 : max_channels;
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        const float level = static_cast<float>(volume_.next()) / 256.0F;
        const double angle = phase_ * (2.0 * std::numbers::pi / whole_cycle);
        const double delay = std::max(depth_.next() / 256.0 * (1.0 + std::sin(angle)), 0.0);
        const auto whole = static_cast<std::uint32_t>(delay);
        const auto part = static_cast<float>(delay - whole);
        const std::uint32_t newer = (position_ + size - whole % size) % size;
        const std::uint32_t older = (newer + size - 1) % size;
        // Both channels are written, so that leaving mono finds no old sound.
        for (std::size_t c = 0; c < max_channels; ++c) {
            buffer[c][position_] = segment.inputs[c][i];
        }
        for (std::size_t c = 0; c < channels; ++c) {
            const float value = buffer[c][newer] + (buffer[c][older] - buffer[c][newer]) * part;
            segment.outputs[c][i] = value * level;
        }
        position_ = position_ + 1 == size ? 0 : position_ + 1;
        phase_ += step;
    }
    if (channels == 1) {
        std::copy_n(segment.outputs[0], segment.frames, segment.outputs[1]);
    }
}

} // namespace tracker::modules
