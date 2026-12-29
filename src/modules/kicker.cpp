// Ported from the SunVox 1.3b engine, psynth/psynths_kicker.cpp.
// Copyright (C) 2002 - 2008 Alex Zolotov <nightradio@gmail.com>
// BSD-3-Clause; see THIRD_PARTY_NOTICES.md for the notice and PROVENANCE.md for the changes.

#include "modules/kicker.h"

#include "modules/frequency.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace tracker::modules {

constinit const std::array<ControllerInfo, Kicker::controller_count> Kicker::controller_info{{
    {"volume", "Volume", "", 0, 256, 256, Scaling::level, Scope::module, 1},
    {"waveform", "Waveform", "triangle/square/sine", 0, 2, 0, Scaling::numeric, Scope::voice, 2},
    {"panning", "Panning", "", 0, 256, 128, Scaling::level, Scope::module, 3},
    {"attack", "Attack", "", 0, 512, 0, Scaling::level, Scope::module, 4},
    {"release", "Release", "", 0, 512, 32, Scaling::level, Scope::module, 5},
    {"volume_boost", "Volume boost", "", 0, 1024, 0, Scaling::level, Scope::module, 6},
    {"acceleration", "Envelope acceleration", "", 0, 1024, 256, Scaling::level, Scope::module, 7},
    {"polyphony", "Polyphony", "voices", 1, 4, 1, Scaling::numeric, Scope::module, 8},
    {"anticlick", "Anticlick", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 9},
    old_behaviour(old_block, "old_times", "Envelope times as before 1.9.6", 0),
    old_behaviour(old_block, "weak_boost", "Boost as from 1.7 to 1.9.5", 1),
    old_behaviour(old_block, "old_levels", "Envelope and boost as in 1.3b", 2),
}};

void Kicker::prepare(const PrepareInfo& info) {
    info_ = info;
    voices_.reset();
}

unsigned Kicker::process(const ProcessArgs& args) noexcept {
    bool audible = false;
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) {
            for (auto* output : segment.outputs) {
                std::fill_n(output, segment.frames, 0.0F);
            }
            for (auto& voice : voices_.first(values_[polyphony])) {
                if (voice.playing) {
                    render(voice, segment);
                    audible = true;
                }
            }
        });
    return audible ? 2 : 0;
}

void Kicker::handle(const Event& event) noexcept {
    switch (event.type) {
    case EventType::note_on: {
        const auto count = static_cast<std::size_t>(values_[polyphony]);
        auto& voice = values_[old_levels] != 0 ? voices_.next(count) : voices_.next_within(count);
        voice = {};
        voice.note = event.note;
        voice.playing = true;
        voice.held = true;
        voice.falling_fast = true;
        voice.fresh = true;
        voice.velocity = event.velocity;
        voice.waveform = values_[waveform];
        voice.phase = values_[anticlick] == 0  ? 0
                      : voice.waveform == sine ? 2 * triangle_zero
                                               : triangle_zero;
        voice.step = phase_step(event.value, info_.sample_rate);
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
        for (auto& voice : voices_.all()) {
            update_gain(voice);
        }
        break;
    case EventType::voice_controller:
        if (auto* voice = voices_.find(event.note);
            voice != nullptr && event.controller == waveform) {
            voice->waveform = event.value;
            update_gain(*voice);
        }
        break;
    case EventType::all_notes_off: // There is no release to wait for: this cuts, as the original.
    case EventType::stop:
        for (auto& voice : voices_.all()) {
            voice.playing = false;
        }
        break;
    case EventType::sample_offset:
    case EventType::relative_offset:
        break;
    }
}

void Kicker::update_gain(Voice& voice) const noexcept {
    const bool coarse = values_[old_levels] != 0; // Rounds the volume twice.
    std::int32_t gain = values_[volume] * voice.velocity;
    if (!coarse && voice.waveform == square) {
        // Later versions apply volume and velocity twice to the square wave.
        gain = static_cast<std::int32_t>(std::int64_t{gain} * gain >> 16);
    }
    const auto gains = pan_gains(coarse ? gain >> 8 << 8 : gain, values_[panning]);
    for (std::size_t c = 0; c < max_channels; ++c) {
        voice.gain[c].set(coarse ? gains[c] >> 8 << 8 : gains[c],
                          voice.fresh ? 0 : info_.smoothing_frames);
    }
}

void Kicker::render(Voice& voice, const Segment& segment) const noexcept {
    switch (voice.waveform) {
    case triangle:
        render(voice, segment, [](std::uint64_t phase) { return triangle_wave(phase); });
        break;
    case square:
        render(voice, segment, [](std::uint64_t phase) { return square_wave(phase); });
        break;
    default:
        render(voice, segment, [](std::uint64_t phase) {
            const auto place = static_cast<double>(phase & 0x1FFFFFU) / 0x200000;
            return static_cast<float>(std::cos(2 * std::numbers::pi * place));
        });
        break;
    }
}

template <typename Wave>
void Kicker::render(Voice& voice, const Segment& segment, Wave wave) const noexcept {
    const bool coarse = values_[old_levels] != 0;
    // The volume has 65536 levels, but 1024 in songs of 1.3b. The pitch always has 1024.
    const unsigned level_bits = coarse ? 20 : 14;
    const std::uint32_t top = envelope_max >> level_bits;
    const auto step = values_[old_times] != 0 ? envelope_step : exact_envelope_step;
    const std::uint32_t attack_step = step(info_.sample_rate, values_[attack]);
    const std::uint32_t release_step = step(info_.sample_rate, values_[release]);
    auto boost = static_cast<std::uint64_t>(values_[volume_boost]) << 20U;
    if (values_[weak_boost] != 0) {
        boost /= 64;
    }
    // Above this, the envelope falls twice as fast.
    const auto slow_level = (1024U - static_cast<std::uint32_t>(values_[acceleration])) << 20U;
    voice.fresh = false;
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        const std::uint64_t envelope = voice.envelope;
        const std::uint64_t phase = voice.phase;
        voice.phase += voice.step * (envelope >> 20U) / 1024;
        if (voice.held) {
            voice.envelope += attack_step;
            if (voice.envelope >= envelope_max) {
                voice.envelope = envelope_max;
                voice.held = false;
            }
        } else {
            // Falling below zero wraps around, to more than the maximum.
            voice.envelope -= release_step;
            if (coarse ? voice.envelope >> 20U > slow_level >> 20U : voice.envelope > slow_level) {
                voice.envelope -= release_step;
            } else if (voice.falling_fast) {
                voice.falling_fast = false;
                voice.envelope = slow_level;
            }
            if (voice.envelope > envelope_max) {
                // The original plays this last frame unless the voice is the first to sound.
                voice.playing = false;
                return;
            }
        }
        // The boost can't be more than seven times the level, so that a slow attack stays one.
        const std::uint64_t boosted =
            std::min<std::uint64_t>(envelope + (coarse ? boost : std::min(boost, envelope * 7)),
                                    envelope_max) >>
            level_bits;
        const auto loudness = static_cast<float>(boosted);
        for (std::size_t c = 0; c < max_channels; ++c) {
            segment.outputs[c][i] +=
                wave(phase) * voice.gain[c].next() / 65536.0F * loudness / static_cast<float>(top);
        }
    }
}

} // namespace tracker::modules
