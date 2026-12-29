// Ported from the SunVox 1.3b engine, psynth/psynths_fm.cpp.
// Copyright (C) 2002 - 2008 Alex Zolotov <nightradio@gmail.com>
// BSD-3-Clause; see THIRD_PARTY_NOTICES.md for the notice and PROVENANCE.md for the changes.

#include "modules/fm.h"

#include "modules/frequency.h"
#include "modules/sine_table.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace tracker::modules {

namespace {

constexpr std::uint32_t sine_size = 4096;
constexpr unsigned phase_shift = 10;     ///< From phase to table index.
constexpr std::uint32_t time_unit = 256; ///< Frames per envelope entry.
constexpr std::int32_t full_level = 16384;
constexpr std::uint32_t first_frames = 3; ///< Needed at once when the conversion begins.
constexpr std::int32_t level_unit = full_level / 256;

using SineTable = std::array<std::int16_t, sine_size>;

/// Neighbours are averaged in place, which also shifts the wave a little. That's part of the sound.
void smooth(SineTable& table, std::uint32_t size) {
    for (std::uint32_t i = 0; i < size; ++i) {
        table[i] = static_cast<std::int16_t>(
            (table[(i - 1) & (size - 1)] + table[(i + 1) & (size - 1)]) / 2);
    }
}

SineTable make_sine() {
    SineTable table{};
    constexpr std::uint32_t coarse_size = 512;
    constexpr std::uint32_t repeat = sine_size / coarse_size;
    for (std::uint32_t i = 0; i < half_sine.size(); ++i) {
        table[i] = static_cast<std::int16_t>(half_sine[i] * 128);
        table[i + half_sine.size()] = static_cast<std::int16_t>(half_sine[i] * -128);
    }
    for (int pass = 0; pass < 16; ++pass) {
        smooth(table, coarse_size);
    }
    for (std::uint32_t i = sine_size; i-- > 0;) {
        table[i] = table[i / repeat];
    }
    for (std::uint32_t pass = 0; pass < repeat; ++pass) {
        smooth(table, sine_size);
    }
    return table;
}

const SineTable sine_table = make_sine();

std::int32_t sine(std::uint32_t index) { return sine_table[index & (sine_size - 1)]; }

/// One cycle, and its beginning again to interpolate.
using ExactTable = std::array<float, sine_size + 1>;

ExactTable make_exact_sine() {
    ExactTable table{};
    for (std::size_t i = 0; i < table.size(); ++i) {
        table[i] = static_cast<float>(
            std::sin(2.0 * std::numbers::pi * static_cast<double>(i) / sine_size));
    }
    return table;
}

const ExactTable exact_table = make_exact_sine();

/// The sine of later versions, for a phase whose 32 bits make a cycle.
float exact_sine(std::uint32_t phase) {
    constexpr unsigned bits = 20;
    const std::size_t index = phase >> bits;
    const float part = static_cast<float>(phase & ((1U << bits) - 1)) / (1U << bits);
    return exact_table[index] + (exact_table[index + 1] - exact_table[index]) * part;
}

/// Cycles as a phase of 32 bits. There are at most 8 of them.
std::uint32_t phase_of_cycles(float cycles) {
    return static_cast<std::uint32_t>(static_cast<std::int64_t>(cycles * 4294967296.0F));
}

/// A frame of 1.3b, of 16 bits. The modulator shifts the carrier by up to 8 cycles, and the
/// feedback the modulator.
std::int32_t modulated_table(std::uint32_t carrier, std::uint32_t modulator, std::int32_t feedback,
                             std::int32_t depth) {
    const std::uint32_t index = modulator >> phase_shift;
    const std::int32_t shift = feedback == 0 ? 0 : sine(index) * feedback / 256;
    const std::int32_t modulation =
        sine(index + static_cast<std::uint32_t>(shift)) * depth / full_level;
    return sine((carrier >> phase_shift) + static_cast<std::uint32_t>(modulation));
}

/// The same of later versions, up to 1.
float modulated_sine(std::uint32_t carrier, std::uint32_t modulator, std::int32_t feedback,
                     float depth) {
    constexpr unsigned to_32_bits = 10; // The phases have 22.
    constexpr float cycles = 8.0F;
    std::uint32_t modulation = 0;
    if (depth != 0.0F) {
        std::uint32_t phase = modulator << to_32_bits;
        if (feedback != 0) {
            phase += phase_of_cycles(exact_sine(phase) * static_cast<float>(feedback) *
                                     (cycles / 256.0F));
        }
        modulation = phase_of_cycles(exact_sine(phase) * depth * (cycles / full_level));
    }
    return exact_sine((carrier << to_32_bits) + modulation);
}

std::uint32_t multiplied(std::uint32_t step, std::int32_t multiplier) {
    return multiplier > 0 ? step * static_cast<std::uint32_t>(multiplier) : step / 2;
}

} // namespace

constinit const std::array<ControllerInfo, Fm::controller_count> Fm::controller_info{{
    {"carrier_volume", "Carrier volume", "", 0, 256, 128, Scaling::level, Scope::module, 1},
    {"modulator_volume", "Modulator volume", "", 0, 256, 48, Scaling::level, Scope::module, 2},
    {"panning", "Panning", "", 0, 256, 128, Scaling::level, Scope::module, 3},
    {"carrier_multiplier", "Carrier multiplier", "", 0, 16, 1, Scaling::level, Scope::module, 4},
    {"modulator_multiplier", "Modulator multiplier", "", 0, 16, 1, Scaling::level, Scope::module,
     5},
    {"modulator_feedback", "Modulator feedback", "", 0, 256, 0, Scaling::level, Scope::module, 6},
    {"carrier_attack", "Carrier attack", "", 0, 512, 32, Scaling::level, Scope::module, 7},
    {"carrier_decay", "Carrier decay", "", 0, 512, 32, Scaling::level, Scope::module, 8},
    {"carrier_sustain", "Carrier sustain", "", 0, 256, 128, Scaling::level, Scope::module, 9},
    {"carrier_release", "Carrier release", "", 0, 512, 64, Scaling::level, Scope::module, 10},
    {"modulator_attack", "Modulator attack", "", 0, 512, 32, Scaling::level, Scope::module, 11},
    {"modulator_decay", "Modulator decay", "", 0, 512, 32, Scaling::level, Scope::module, 12},
    {"modulator_sustain", "Modulator sustain", "", 0, 256, 128, Scaling::level, Scope::module, 13},
    {"modulator_release", "Modulator release", "", 0, 512, 64, Scaling::level, Scope::module, 14},
    {"modulator_scaling", "Modulator scaling per key", "", 0, 4, 0, Scaling::level, Scope::module,
     15},
    {"polyphony", "Polyphony", "voices", 1, 16, 4, Scaling::numeric, Scope::module, 16},
    {"mode", "Mode", "HQ/HQ mono/LQ/LQ mono", 0, 3, 0, Scaling::numeric, Scope::module, 17},
    old_behaviour(old_block, "old_voices", "Voice order as before 2.1.3", 0),
    old_behaviour(old_block, "old_sine", "Sine as in 1.3b", 1),
}};

void Fm::Envelope::build(std::int32_t peak, std::int32_t sustain, std::int32_t attack,
                         std::int32_t decay, std::int32_t release) noexcept {
    // Entries beyond the end keep their values: a voice may still read one of them.
    const auto line = [this](std::int32_t from, std::int32_t to, std::int32_t start,
                             std::int32_t end) {
        const std::int32_t change = (end - start) * 65536 / std::max(to - from, 1);
        std::int64_t level = std::int64_t{start} * 65536; // The last step can exceed 32 bits.
        for (std::int32_t i = from; i <= to; ++i) {
            levels[static_cast<std::size_t>(i)] = static_cast<std::int32_t>(level);
            level += change;
        }
    };
    line(0, attack, 0, peak);
    line(attack, attack + decay, peak, sustain);
    line(attack + decay, attack + decay + release, sustain, 0);
    sustain_end = static_cast<std::uint32_t>(attack + decay);
    size = static_cast<std::uint32_t>(attack + decay + release);
}

std::int32_t Fm::Envelope::at(std::uint32_t time, bool interpolate) const noexcept {
    const std::size_t index = time / time_unit;
    const auto level = [this](std::size_t i) { return levels[i] >> 16; };
    if (!interpolate) {
        return level(index);
    }
    const auto part = static_cast<std::int32_t>(time % time_unit);
    return (part * level(index + 1) + (256 - part) * level(index)) / 256;
}

float Fm::Envelope::exactly_at(std::uint32_t time, bool interpolate) const noexcept {
    const std::size_t index = time / time_unit;
    constexpr float unit = 1.0F / 65536.0F;
    const auto level = static_cast<float>(levels[index]) * unit;
    if (!interpolate) {
        return level;
    }
    const float part = static_cast<float>(time % time_unit) * (1.0F / time_unit);
    return level + (static_cast<float>(levels[index + 1]) * unit - level) * part;
}

void Fm::prepare(const PrepareInfo& info) {
    info_ = info;
    smoothing_frames_ = static_cast<std::uint32_t>(std::uint64_t{info.smoothing_frames} *
                                                   internal_rate / info.sample_rate);
    voices_.reset();
    envelopes_changed_ = true;
    max_output_frames_ =
        std::clamp(static_cast<std::uint32_t>(std::uint64_t{chunk - first_frames - 1} *
                                              info.sample_rate / internal_rate),
                   1U, chunk);
    position_ = 0;
    previous_ = {};
    next_ = {};
    around_ = {};
    waiting_ = true;
}

unsigned Fm::process(const ProcessArgs& args) noexcept {
    bool audible = false;
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) { audible = render(segment) || audible; });
    return audible ? 2 : 0;
}

void Fm::handle(const Event& event) noexcept {
    switch (event.type) {
    case EventType::note_on: {
        if (values_[old_sine] == 0 && silent()) {
            waiting_ = true;
            position_ = 0;
        }
        const auto count = static_cast<std::size_t>(values_[polyphony]);
        auto& voice = values_[old_voices] != 0 ? voices_.next(count) : voices_.next_released(count);
        const auto leftover = voice.last;
        // 1.3b just cuts a note whose voice is taken.
        const bool taken = voice.playing && values_[old_sine] == 0 && values_[carrier_attack] != 0;
        voice = {};
        if (taken) {
            voice.leftover = leftover;
            voice.fade = takeover_frames;
        }
        voice.note = event.note;
        voice.playing = true;
        voice.held = true;
        voice.fresh = true;
        voice.velocity = event.velocity;
        voice.key = event.key;
        voice.step = static_cast<std::uint32_t>(phase_step(event.value, internal_rate));
        update_gain(voice);
        break;
    }
    case EventType::note_off:
        if (auto* voice = voices_.find(event.note)) {
            voice->held = false;
        }
        break;
    case EventType::pitch:
        if (auto* voice = voices_.find(event.note)) {
            voice->step = static_cast<std::uint32_t>(phase_step(event.value, internal_rate));
        }
        break;
    case EventType::velocity:
        if (auto* voice = voices_.find(event.note)) {
            voice->velocity = event.velocity;
            update_gain(*voice);
        }
        break;
    case EventType::controller:
        set_controller(event.controller, event.value);
        envelopes_changed_ = true;
        for (auto& voice : voices_.all()) {
            update_gain(voice);
        }
        break;
    case EventType::all_notes_off:
        for (auto& voice : voices_.all()) {
            voice.held = false;
        }
        break;
    case EventType::stop:
        for (auto& voice : voices_.all()) {
            voice.playing = false;
        }
        position_ = 0;
        previous_ = {};
        next_ = {};
        around_ = {};
        waiting_ = true;
        break;
    case EventType::voice_controller:
    case EventType::sample_offset:
    case EventType::relative_offset:
        break;
    }
}

void Fm::update_gain(Voice& voice) const noexcept {
    const bool old = values_[old_sine] != 0; // Rounds to one of 256 levels.
    const std::int32_t gain = values_[carrier_volume] * voice.velocity;
    const auto gains = pan_gains(old ? gain >> 8 : gain, values_[panning]);
    for (std::size_t c = 0; c < max_channels; ++c) {
        voice.gain[c].set(gains[c], voice.fresh ? 0 : smoothing_frames_);
    }
}

void Fm::update_envelopes() noexcept {
    carrier_envelope_.build(full_level, values_[carrier_sustain] * level_unit,
                            values_[carrier_attack], values_[carrier_decay],
                            values_[carrier_release]);
    const std::int32_t shortest_release = values_[old_sine] != 0 ? 0 : 1;
    modulator_envelope_.build(values_[modulator_volume] * level_unit,
                              values_[modulator_volume] * values_[modulator_sustain] / 256 *
                                  level_unit,
                              values_[modulator_attack], values_[modulator_decay],
                              std::max(values_[modulator_release], shortest_release));
}

bool Fm::render(const Segment& segment) noexcept {
    if (envelopes_changed_) {
        envelopes_changed_ = false;
        update_envelopes();
    }
    const std::uint32_t rate = info_.sample_rate;
    bool audible = false;
    for (std::uint32_t done = 0; done < segment.frames;) {
        const std::uint32_t frames = std::min(segment.frames - done, max_output_frames_);
        if (rate == internal_rate) {
            audible = render_voices(frames) || audible;
            for (std::size_t c = 0; c < max_channels; ++c) {
                std::copy_n(buffer_[c].data(), frames, segment.outputs[c] + done);
            }
        } else if (values_[old_sine] == 0) {
            audible = convert(segment, done, frames) || audible;
        } else {
            // Straight lines between the internal frames. The position carries over, so that the
            // result doesn't depend on the block size.
            const auto needed = static_cast<std::uint32_t>(
                (position_ + std::uint64_t{frames} * internal_rate) / rate);
            audible = render_voices(needed) || audible || previous_ != decltype(previous_){} ||
                      next_ != decltype(next_){};
            std::uint32_t used = 0;
            for (std::uint32_t i = 0; i < frames; ++i) {
                for (position_ += internal_rate; position_ >= rate; position_ -= rate) {
                    previous_ = next_;
                    next_ = {buffer_[0][used], buffer_[1][used]};
                    ++used;
                }
                const float part = static_cast<float>(position_) / static_cast<float>(rate);
                for (std::size_t c = 0; c < max_channels; ++c) {
                    segment.outputs[c][done + i] = previous_[c] + (next_[c] - previous_[c]) * part;
                }
            }
        }
        done += frames;
    }
    return audible;
}

bool Fm::silent() noexcept {
    return std::ranges::none_of(voices_.all(), &Voice::playing) && around_ == decltype(around_){};
}

bool Fm::convert(const Segment& segment, std::uint32_t begin, std::uint32_t frames) noexcept {
    constexpr unsigned fraction_bits = 16;
    constexpr std::uint32_t one = 1U << fraction_bits;
    const std::uint32_t step = (internal_rate << fraction_bits) / info_.sample_rate;
    if (silent()) {
        for (float* const output : segment.outputs) {
            std::fill_n(output + begin, frames, 0.0F);
        }
        return false;
    }
    const std::uint32_t first = waiting_ ? first_frames : 0;
    render_voices(first + ((position_ + frames * step) >> fraction_bits));
    std::uint32_t used = 0;
    const auto advance = [&] {
        for (std::size_t c = 0; c < max_channels; ++c) {
            auto& around = around_[c];
            around = {around[1], around[2], around[3], buffer_[c][used]};
        }
        ++used;
    };
    while (used < first) {
        advance();
    }
    waiting_ = false;
    for (std::uint32_t i = 0; i < frames; ++i) {
        const float part = static_cast<float>(position_) / static_cast<float>(one);
        for (std::size_t c = 0; c < max_channels; ++c) {
            segment.outputs[c][begin + i] = spline(around_[c], part);
        }
        for (position_ += step; position_ >= one; position_ -= one) {
            advance();
        }
    }
    return true;
}

bool Fm::render_voices(std::uint32_t frames) noexcept {
    for (auto& channel : buffer_) {
        std::fill_n(channel.begin(), frames, 0.0F);
    }
    if (frames == 0) {
        return false;
    }
    bool audible = false;
    for (auto& voice : voices_.first(values_[polyphony])) {
        if (voice.playing) {
            if (values_[old_sine] != 0) {
                render<true>(voice, frames);
            } else {
                render<false>(voice, frames);
            }
            audible = true;
        }
    }
    if (values_[mode] % 2 == 1) {
        std::copy_n(buffer_[0].begin(), frames, buffer_[1].begin());
    }
    return audible;
}

template <bool OldSine> void Fm::render(Voice& voice, std::uint32_t frames) noexcept {
    voice.fresh = false;
    const bool interpolate = values_[mode] < 2;
    const std::size_t channels = values_[mode] % 2 == 1 ? 1 : max_channels;
    const std::uint32_t carrier_step = multiplied(voice.step, values_[carrier_multiplier]);
    const std::uint32_t modulator_step = multiplied(voice.step, values_[modulator_multiplier]);
    const std::int32_t feedback = values_[modulator_feedback];
    std::int32_t scaling = 128; // Higher keys get less modulation.
    for (std::int32_t i = 0; i < values_[modulator_scaling]; ++i) {
        scaling = scaling * (128 - voice.key) / 128;
    }
    const std::uint32_t carrier_hold = carrier_envelope_.sustain_end * time_unit;
    const std::uint32_t modulator_hold = modulator_envelope_.sustain_end * time_unit;
    const std::uint32_t carrier_end = carrier_envelope_.size * time_unit;
    const std::uint32_t modulator_end = modulator_envelope_.size * time_unit;

    for (std::uint32_t i = 0; i < frames; ++i) {
        std::int32_t old_wave = 0;
        std::int32_t old_level = 0;
        float new_wave = 0.0F;
        if constexpr (OldSine) {
            const std::int32_t depth =
                modulator_envelope_.at(voice.modulator_time, interpolate) * scaling / 128;
            old_level = carrier_envelope_.at(voice.carrier_time, interpolate);
            old_wave = modulated_table(voice.carrier_phase, voice.modulator_phase, feedback, depth);
        } else {
            const float depth = modulator_envelope_.exactly_at(voice.modulator_time, interpolate) *
                                static_cast<float>(scaling) * (1.0F / 128.0F);
            new_wave = modulated_sine(voice.carrier_phase, voice.modulator_phase, feedback, depth) *
                       carrier_envelope_.exactly_at(voice.carrier_time, interpolate) *
                       (1.0F / full_level);
        }
        voice.carrier_phase += carrier_step;
        voice.modulator_phase += modulator_step;
        ++voice.carrier_time;
        ++voice.modulator_time;
        if (voice.held) {
            voice.carrier_time = std::min(voice.carrier_time, carrier_hold);
            voice.modulator_time = std::min(voice.modulator_time, modulator_hold);
        } else {
            if (voice.carrier_time >= carrier_end) {
                // The original plays this last frame unless the voice is the first to sound.
                voice.playing = false;
                return;
            }
            if (voice.modulator_time >= modulator_end) {
                // 1.3b goes through the last step of the envelope again and again.
                voice.modulator_time =
                    OldSine && modulator_end != 0 ? modulator_end - time_unit : modulator_end;
            }
        }
        for (std::size_t c = 0; c < channels; ++c) {
            const float gain = voice.gain[c].next();
            if constexpr (OldSine) {
                buffer_[c][i] += from_int16(old_wave * static_cast<std::int32_t>(gain) / 256 *
                                            old_level / full_level);
            } else {
                const float old_part =
                    static_cast<float>(voice.fade) * (1.0F / static_cast<float>(takeover_frames));
                voice.last[c] = new_wave * gain * (1.0F / 65536.0F) * (1.0F - old_part) +
                                voice.leftover[c] * old_part;
                buffer_[c][i] += voice.last[c];
            }
        }
        if constexpr (!OldSine) {
            voice.fade -= voice.fade > 0 ? 1 : 0;
        }
    }
}

} // namespace tracker::modules
