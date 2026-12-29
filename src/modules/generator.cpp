// Ported from the SunVox 1.3b engine, psynth/psynths_generator.cpp.
// Copyright (C) 2002 - 2008 Alex Zolotov <nightradio@gmail.com>
// BSD-3-Clause; see THIRD_PARTY_NOTICES.md for the notice and PROVENANCE.md for the changes.

#include "modules/generator.h"

#include "modules/frequency.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string_view>
#include <utility>

namespace tracker::modules {

namespace {

constexpr std::int32_t modulation_pitch = 100; // In quarter units; sets the modulation depth.

/// Where the sines are in their cycle of 32 steps. They begin at 0 when a voice does.
constexpr std::uint64_t sine_phase(std::uint64_t phase) { return phase - triangle_zero; }

/// A sine over 32 steps.
float sine_wave(std::uint64_t phase) {
    constexpr float scale = std::numbers::pi_v<float> / static_cast<float>(16U << 16U);
    return std::sin(static_cast<float>(phase & 0x1FFFFFU) * scale);
}

constexpr std::uint32_t whole(std::uint64_t phase) {
    return static_cast<std::uint32_t>(phase >> 16U);
}
constexpr std::int32_t fraction(std::uint64_t phase) {
    return static_cast<std::int32_t>(phase & 0xFFFFU);
}

/// After 2^(n + 15) units of the phase, a waveform repeats.
constexpr unsigned period_bits(std::int32_t wave) noexcept {
    switch (wave) {
    case Generator::triangle:
    case Generator::saw:
    case Generator::absolute_sine:
    case Generator::pulse_sine:
        return 5;
    case Generator::drawn:
        return 8;
    case Generator::noise:
        return 16;
    default:
        return 6;
    }
}

} // namespace

constinit const std::array<ControllerInfo, Generator::controller_count> Generator::controller_info{{
    {"volume", "Volume", "", 0, 256, 128, Scaling::level, Scope::module, 1},
    {"waveform", "Waveform", "triangle/saw/square/noise/drawn/sine/half sine/abs sine/pulse sine",
     0, 8, 0, Scaling::numeric, Scope::voice, 2},
    {"panning", "Panning", "", 0, 256, 128, Scaling::level, Scope::voice, 3},
    {"attack", "Attack", "", 0, 512, 0, Scaling::level, Scope::module, 4},
    {"release", "Release", "", 0, 512, 0, Scaling::level, Scope::module, 5},
    {"polyphony", "Polyphony", "voices", 1, 16, 8, Scaling::numeric, Scope::module, 6},
    {"mode", "Mode", "stereo/mono", 0, 1, 0, Scaling::numeric, Scope::module, 7},
    {"sustain", "Sustain", "off/on", 0, 1, 1, Scaling::numeric, Scope::module, 8},
    {"modulation", "Frequency modulation", "", 0, 256, 0, Scaling::level, Scope::module, 9},
    {"duty_cycle", "Duty cycle", "", 0, 1022, 511, Scaling::level, Scope::module, 10},
    old_behaviour(old_block, "old_times", "Envelope times as before 1.9.6", 0),
    old_behaviour(old_block, "old_square", "Modulated square as before 2.0.0.5", 1),
    old_behaviour(old_block, "old_voices", "Voice order as before 2.1.3", 2),
    old_behaviour(old_block, "coarse_levels", "Envelope levels as in 1.3b", 3),
}};

struct Generator::Settings {
    std::uint32_t attack_step = 0;
    std::uint32_t release_step = 0;
    std::uint64_t modulation_step = 0; ///< Added to the phase at full input. 0 is off.
    unsigned envelope_shift = 0;       ///< Leaves out bits that don't count.
    bool enveloped = false;
    unsigned channels = 0;
};

void Generator::load_data(std::span<const DataBlock> blocks, std::vector<std::string>& issues) {
    const auto bytes = find_data(blocks, 0);
    if (bytes.size() >= drawn_size) {
        for (std::size_t i = 0; i < drawn_size; ++i) {
            drawing_[i] = static_cast<std::int8_t>(read_i8(bytes, i));
        }
    } else if (!bytes.empty()) {
        issues.emplace_back("the drawn waveform is damaged");
    }
}

void Generator::prepare(const PrepareInfo& info) {
    info_ = info;
    voices_.reset();
}

unsigned Generator::process(const ProcessArgs& args) noexcept {
    bool audible = false;
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) {
            Settings settings;
            settings.channels = values_[mode] == 0 ? 2 : 1;
            const auto step = values_[old_times] != 0 ? envelope_step : exact_envelope_step;
            settings.attack_step = step(info_.sample_rate, values_[attack]);
            settings.release_step = step(info_.sample_rate, values_[release]);
            settings.envelope_shift = values_[coarse_levels] != 0 ? 20 : 15;
            if (values_[modulation] != 0) {
                const auto depth = static_cast<std::uint32_t>(values_[modulation]) * 32U;
                settings.modulation_step =
                    phase_step(modulation_pitch * 4, info_.sample_rate) * depth >> 16U;
            }
            settings.enveloped =
                values_[attack] != 0 || values_[release] != 0 || values_[modulation] != 0;
            for (auto* output : segment.outputs) {
                std::fill_n(output, segment.frames, 0.0F);
            }
            for (auto& voice : voices_.first(values_[polyphony])) {
                if (voice.playing) {
                    audible = render(voice, segment, settings) || audible;
                }
            }
            if (settings.channels == 1) {
                std::copy_n(segment.outputs[0], segment.frames, segment.outputs[1]);
            }
        });
    return audible ? 2 : 0;
}

void Generator::handle(const Event& event) noexcept {
    switch (event.type) {
    case EventType::note_on:
        note_on(event);
        break;
    case EventType::note_off:
        if (auto* voice = voices_.find(event.note)) {
            voice->held = false;
        }
        break;
    case EventType::pitch:
        if (auto* voice = voices_.find(event.note)) {
            voice->step = phase_step(event.value, info_.sample_rate);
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
        if (event.controller == volume || event.controller == panning) {
            for (auto& voice : voices_.all()) {
                update_gain(voice);
            }
        }
        break;
    case EventType::voice_controller:
        if (auto* voice = voices_.find(event.note)) {
            if (event.controller == waveform) {
                voice->waveform = event.value;
            } else if (event.controller == panning) {
                voice->panning = event.value;
                update_gain(*voice);
            }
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
        break;
    case EventType::sample_offset:
    case EventType::relative_offset:
        if (auto* voice = voices_.find(event.note)) {
            voice->phase = std::uint64_t{phase_of(event)} << period_bits(voice->waveform);
        }
        break;
    }
}

void Generator::note_on(const Event& event) noexcept {
    const auto count = static_cast<std::size_t>(values_[polyphony]);
    auto& voice = values_[old_voices] != 0 ? voices_.next(count) : voices_.next_released(count);
    voice = {};
    voice.note = event.note;
    voice.playing = true;
    voice.held = true;
    voice.fresh = true;
    voice.velocity = event.velocity;
    voice.waveform = values_[waveform];
    voice.panning = pan_center;
    voice.phase = triangle_zero;
    voice.step = phase_step(event.value, info_.sample_rate);
    voice.envelope = values_[attack] == 0 ? envelope_max : 0;
    update_gain(voice);
}

void Generator::update_gain(Voice& voice) const noexcept {
    const std::int32_t pan =
        std::clamp(values_[panning] + voice.panning - pan_center, 0, 2 * pan_center);
    const auto gains = pan_gains(values_[volume] * voice.velocity >> 8, pan);
    for (std::size_t c = 0; c < max_channels; ++c) {
        voice.gain[c].set(gains[c], voice.fresh ? 0 : info_.smoothing_frames);
    }
}

bool Generator::render(Voice& voice, const Segment& segment, const Settings& settings) noexcept {
    voice.fresh = false;
    if (values_[attack] == 0 && values_[release] == 0 && (!voice.held || values_[sustain] == 0)) {
        voice.held = false;
        voice.playing = false;
        return false;
    }
    const auto duty = static_cast<std::uint32_t>(values_[duty_cycle]); // Of 1024.
    switch (voice.waveform) {
    case triangle:
        render(voice, segment, settings,
               [](std::uint64_t phase, unsigned) { return triangle_wave(phase); });
        break;
    case saw:
        render(voice, segment, settings, [](std::uint64_t phase, unsigned) {
            return from_int16(32767 - fraction(phase) / 16 -
                              static_cast<std::int32_t>(whole(phase) & 15U) * 4096);
        });
        break;
    case square:
        render(voice, segment, settings, [duty](std::uint64_t phase, unsigned) {
            return from_int16((phase >> 11U & 1023U) > duty ? 32767 : -32767);
        });
        break;
    case noise:
        if (!info_.noise) {
            return false;
        }
        render(voice, segment, settings,
               [&table = *info_.noise](std::uint64_t phase, unsigned channel) {
                   // The channels read different halves, which makes the noise stereo.
                   return from_int16(table[(whole(phase) + channel * 16384U) & 32767U] * 256);
               });
        break;
    case drawn:
        render(voice, segment, settings, [this](std::uint64_t phase, unsigned) {
            return from_int16(drawing_[whole(phase) >> 2U & 31U] * 256);
        });
        break;
    case half_sine:
        render(voice, segment, settings, [](std::uint64_t phase, unsigned) {
            const auto at = sine_phase(phase);
            return (at & 0x100000U) == 0 ? sine_wave(at) : 0.0F;
        });
        break;
    case absolute_sine:
        render(voice, segment, settings, [](std::uint64_t phase, unsigned) {
            return sine_wave(sine_phase(phase) & 0xFFFFFU);
        });
        break;
    case pulse_sine:
        render(voice, segment, settings, [duty](std::uint64_t phase, unsigned) {
            const auto at = sine_phase(phase) & 0xFFFFFU;
            return at >> 10U < duty ? sine_wave(at) : 0.0F;
        });
        break;
    default:
        render(voice, segment, settings,
               [](std::uint64_t phase, unsigned) { return sine_wave(sine_phase(phase)); });
        break;
    }
    return true;
}

template <typename Wave>
void Generator::render(Voice& voice, const Segment& segment, const Settings& settings,
                       Wave wave) noexcept {
    const bool twice =
        values_[old_square] != 0 && settings.modulation_step != 0 && voice.waveform == square;
    const float envelope_scale = 1.0F / static_cast<float>(envelope_max >> settings.envelope_shift);
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        // The original plays one more frame, unless the voice is the first to sound in the block.
        // That would make the output depend on the block size, so here it's never played.
        if (settings.enveloped && !voice.held && voice.envelope < settings.release_step) {
            voice.playing = false;
            return;
        }
        for (unsigned c = 0; c < settings.channels; ++c) {
            const float gain = voice.gain[c].next();
            float value = wave(voice.phase, c) * gain / 256.0F;
            if (twice) {
                value = value * gain / 256.0F;
            }
            if (settings.enveloped) {
                value = value * static_cast<float>(voice.envelope >> settings.envelope_shift) *
                        envelope_scale;
            }
            segment.outputs[c][i] += value;
        }
        voice.phase += voice.step;
        if (!settings.enveloped) {
            continue;
        }
        if (voice.held) {
            voice.envelope = std::min(voice.envelope + settings.attack_step, envelope_max);
            if (voice.envelope == envelope_max && values_[sustain] == 0) {
                voice.held = false;
            }
        } else {
            voice.envelope -= settings.release_step;
        }
        if (settings.modulation_step != 0) {
            const float input = segment.inputs[0][i];
            const float size = std::fabs(input);
            // Written so that an invalid input counts as full scale.
            const auto level = static_cast<std::uint64_t>(
                size < 1.0F ? std::min(static_cast<std::int32_t>(size * 32768.0F), 32767) : 32767);
            const std::uint64_t change = settings.modulation_step * level >> 16U;
            voice.phase += input < 0.0F ? 0 - change : change;
        }
    }
}

} // namespace tracker::modules
