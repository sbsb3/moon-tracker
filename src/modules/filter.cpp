// Ported from the SunVox 1.3b engine, psynth/psynths_filter.cpp.
// Copyright (C) 2002 - 2008 Alex Zolotov <nightradio@gmail.com>
// BSD-3-Clause; see THIRD_PARTY_NOTICES.md for the notice and PROVENANCE.md for the changes.
//
// The method is the state variable filter from Hal Chamberlin, "Musical Applications of
// Microprocessors", 2nd edition, Hayden 1985, pages 490 to 492.
//
// The LFO, the exponential frequency and the roll-off are written from the user manual and the
// output of SunVox 2.1.4d; see docs/effect-modules.md.

#include "modules/filter.h"

#include <algorithm>

namespace tracker::modules {

namespace {

constexpr std::uint32_t ticks_per_second = 200;
constexpr std::int32_t unit = 256; ///< Fractions of a moving setting.
constexpr std::int32_t max_volume = 256;
constexpr std::int32_t max_frequency = 14000;
constexpr std::int32_t max_resonance = 1530;
constexpr std::int32_t full_damping = 1536; ///< Without resonance.

enum Type : std::int32_t { low_pass, high_pass, band_pass, notch };
enum Mode : std::int32_t { high_quality, high_quality_mono, low_quality, low_quality_mono };

[[nodiscard]] constexpr bool is_mono(std::int32_t mode) noexcept {
    return mode == high_quality_mono || mode == low_quality_mono;
}

void approach(std::int32_t& moving, std::int32_t target, std::int32_t step) noexcept {
    if (moving / unit > target) {
        moving -= step;
        if (moving / unit < target) {
            moving = target * unit;
        }
    } else if (moving / unit < target) {
        moving += step;
        if (moving / unit > target) {
            moving = target * unit;
        }
    }
}

} // namespace

constinit const std::array<ControllerInfo, Filter::controller_count> Filter::controller_info{{
    {"volume", "Volume", "", 0, max_volume, 256, Scaling::level, Scope::module, 1},
    {"frequency", "Freq", "Hz", 0, max_frequency, 14000, Scaling::level, Scope::module, 2},
    {"resonance", "Resonance", "", 0, max_resonance, 0, Scaling::level, Scope::module, 3},
    {"type", "Type", "l/h/b/n", 0, 3, 0, Scaling::numeric, Scope::module, 4},
    {"response", "Response", "", 0, 256, 256, Scaling::level, Scope::module, 5},
    {"mode", "Mode", "HQ/HQmono/LQ/LQmono", 0, 3, 0, Scaling::numeric, Scope::module, 6},
    {"impulse", "Impulse", "Hz", 0, max_frequency, 0, Scaling::level, Scope::module, 7},
    {"mix", "Mix", "", 0, 256, 256, Scaling::level, Scope::module, 8},
    {"lfo_frequency", "LFO frequency", "", 0, 1024, 8, Scaling::level, Scope::module, 9},
    {"lfo_amplitude", "LFO amplitude", "", 0, 256, 0, Scaling::level, Scope::module, 10},
    {"set_lfo_phase", "Set LFO phase", "", 0, 256, 0, Scaling::level, Scope::module, 11},
    {"exponential", "Exponential frequency", "off/on", 0, 1, 0, Scaling::numeric, Scope::module,
     12},
    {"rolloff", "Roll-off", "12 dB/24 dB/36 dB/48 dB", 0, 3, 0, Scaling::numeric, Scope::module,
     13},
    {"lfo_frequency_unit", "LFO frequency unit", FilterLfo::unit_names, 0, 6, 0, Scaling::numeric,
     Scope::module, 14},
    {"lfo_waveform", "LFO waveform", FilterLfo::waveform_names, 0, 4, 0, Scaling::numeric,
     Scope::module, 15},
}};

void Filter::prepare(const PrepareInfo& info) {
    info_ = info;
    // SunVox 2 starts at the stored settings, without an impulse. 1.3b moved there from its
    // defaults.
    values_[impulse] = 0;
    static_cast<void>(begin_again());
}

bool Filter::begin_again() noexcept {
    fine_clock_.reset(info_.sample_rate);
    fine_clock_.set_rate(FilterLfo::rate(values_[lfo_frequency_unit]));
    clear();
    lfo_.prepare(info_.seed, FilterLfo::phase(values_[set_lfo_phase]), values_[lfo_waveform]);
    moving_volume_ = values_[volume] * unit;
    moving_frequency_ = target_frequency() * unit;
    moving_resonance_ = values_[resonance] * unit;
    apply_impulse();
    update_gains(0);
    return true;
}

unsigned Filter::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) { render(segment, args.timing); });
    return 2;
}

void Filter::handle(const Event& event) noexcept {
    if (event.type == EventType::controller) {
        set_controller(event.controller, event.value);
        apply_impulse();
        update_gains(info_.smoothing_frames);
        if (event.controller == lfo_frequency_unit) {
            fine_clock_.set_rate(FilterLfo::rate(values_[lfo_frequency_unit]));
        } else if (event.controller == set_lfo_phase) {
            lfo_.restart(FilterLfo::phase(values_[set_lfo_phase], event.automation),
                         values_[lfo_waveform]);
        }
    } else if (event.type == EventType::note_on) {
        lfo_.restart(FilterLfo::phase(values_[set_lfo_phase]), values_[lfo_waveform]);
    } else if (event.type == EventType::stop || event.type == EventType::all_notes_off) {
        clear();
    }
}

void Filter::clear() noexcept {
    states_ = {};
    tick_position_ = 0;
}

void Filter::apply_impulse() noexcept {
    if (values_[impulse] != 0) {
        moving_frequency_ = values_[impulse] * unit;
        values_[impulse] = 0;
    }
}

bool Filter::advance_clock() noexcept {
    if (values_[lfo_frequency_unit] != FilterLfo::own) {
        return fine_clock_.advance(1);
    }
    if (++tick_position_ < info_.sample_rate / ticks_per_second) {
        return false;
    }
    tick_position_ = 0;
    return true;
}

std::int32_t Filter::target_frequency() const noexcept {
    std::int32_t hertz = values_[frequency];
    if (values_[exponential] != 0) {
        hertz = hertz * hertz / max_frequency;
    }
    if (values_[lfo_amplitude] != 0) {
        // The whole swing stays within the range of the frequency.
        constexpr std::int32_t widest = max_frequency / 2;
        const std::int32_t depth = widest * values_[lfo_amplitude] / 256;
        hertz = std::clamp(hertz, depth, max_frequency - depth) +
                widest * lfo_.value() / FilterLfo::max_value * values_[lfo_amplitude] / 256;
    }
    return hertz;
}

void Filter::tick(const Timing& timing) noexcept {
    lfo_.step(values_[lfo_frequency_unit], values_[lfo_frequency], values_[lfo_waveform], timing,
              info_.sample_rate);
    const std::int32_t speed = values_[response];
    approach(moving_frequency_, target_frequency(), speed * max_frequency);
    approach(moving_resonance_, values_[resonance], speed * max_resonance);
    // In 1.3b, a rising volume ignored the response.
    approach(moving_volume_, values_[volume], speed * max_volume);
    update_gains(info_.smoothing_frames);
}

void Filter::update_gains(std::uint32_t ramp_frames) noexcept {
    const std::int32_t gain = moving_volume_ / unit;
    // In 1/65536, since SunVox 2 doesn't round them.
    wet_gain_.set(gain * values_[mix], ramp_frames);
    dry_gain_.set(gain * (256 - values_[mix]), ramp_frames);
}

Filter::Coefficients Filter::coefficients() const noexcept {
    const auto rate = static_cast<std::int32_t>(info_.sample_rate);
    const std::int32_t hertz = moving_frequency_ / unit;
    // Twice the frequency as a fraction of the rate, halved in both modes: the high quality one
    // runs the filter twice per frame, and the other one sounds an octave lower than it should.
    const std::int32_t ratio =
        values_[mode] < low_quality ? hertz * 32768 / (rate * 2) : hertz / 2 * 32768 / rate;
    constexpr std::int32_t two_pi = 6433; // In 1/1024.
    return {static_cast<float>(std::min(two_pi * ratio / 32768, 1023)),
            static_cast<float>(full_damping - moving_resonance_ / unit)};
}

float Filter::filter(State& state, float input, Coefficients by) const noexcept {
    const auto pass = [&](float from_low, float from_band) {
        State next;
        next.low = from_low + by.frequency * from_band / 1024.0F;
        const float high = input - next.low - by.damping * from_band / 1024.0F;
        next.band = by.frequency * high / 1024.0F + from_band;
        next.last = high;
        return next;
    };
    const State before = state;
    const State first = pass(before.low, before.band);
    const std::int32_t shape = values_[type];
    float output = 0.0F;
    if (values_[mode] < low_quality) {
        const State second = pass(first.low, first.band);
        state.low = second.low;
        state.band = second.band;
        switch (shape) {
        case low_pass:
            output = (before.low + first.low) / 2.0F;
            break;
        case high_pass:
            output = (before.last + first.last) / 2.0F;
            state.last = second.last;
            break;
        case band_pass:
            output = (before.band + first.band) / 2.0F;
            break;
        default:
            output = (before.last + (first.last + first.low)) / 2.0F;
            state.last = second.last + second.low;
        }
    } else {
        state.low = first.low;
        state.band = first.band;
        switch (shape) {
        case low_pass:
            output = first.low;
            break;
        case high_pass:
            output = first.last;
            break;
        case band_pass:
            output = first.band;
            break;
        default:
            output = first.last + first.low;
        }
    }
    if (by.frequency == 0.0F && (shape == low_pass || shape == band_pass)) {
        // It would hold its last level for ever. SunVox 2 lets what is heard fade, by as much in a
        // frame at any sample rate, and keeps the rest until the filter opens again.
        constexpr float kept = 1.0F - 1.0F / 256.0F;
        (shape == low_pass ? state.low : state.band) *= kept;
    }
    state.low = without_denormals(state.low);
    state.band = without_denormals(state.band);
    return output;
}

void Filter::render(const Segment& segment, const Timing& timing) noexcept {
    const bool mono = is_mono(values_[mode]);
    const std::size_t channels = mono ? 1 : max_channels;
    const auto stages = static_cast<std::size_t>(values_[rolloff]) + 1;
    Coefficients by = coefficients();
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        const Coefficients plain{by.frequency, static_cast<float>(full_damping)};
        // Without a mix, the filter stands still. At zero volume it goes on.
        const bool filtering = values_[mix] != 0 || !wet_gain_.off();
        const float dry_gain = dry_gain_.next() / 65536.0F;
        const float wet_gain = wet_gain_.next() / 65536.0F;
        for (std::size_t c = 0; c < channels; ++c) {
            const float input = segment.inputs[c][i];
            float value = input * dry_gain;
            if (filtering) {
                float filtered = input;
                for (std::size_t s = 0; s + 1 < stages; ++s) {
                    filtered = filter(states_[c][s], filtered, plain);
                }
                // Only the last stage has the resonance.
                filtered = filter(states_[c][stages - 1], filtered, by);
                value += filtered * wet_gain;
            }
            segment.outputs[c][i] = value;
        }
        if (mono) {
            segment.outputs[1][i] = segment.outputs[0][i];
        }
        if (advance_clock()) {
            tick(timing);
            by = coefficients();
        }
    }
    if (mono) {
        states_[1] = states_[0]; // So that stereo can go on without a jump.
    }
}

} // namespace tracker::modules
