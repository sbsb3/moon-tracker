// Ported from the SunVox 1.3b engine, psynth/psynths_distortion.cpp.
// Copyright (C) 2002 - 2008 Alex Zolotov <nightradio@gmail.com>
// BSD-3-Clause; see THIRD_PARTY_NOTICES.md for the notice and PROVENANCE.md for the changes.
// The types from "triangle fold" on and the noise are newer and not ported. docs/effect-modules.md
// says how they were measured.

#include "modules/distortion.h"

#include <algorithm>
#include <cmath>

namespace tracker::modules {

namespace {

constexpr std::int32_t all_bits = 16;
constexpr std::int32_t full_rate = 44100; ///< The setting that turns the lower rate off.

float with_fewer_bits(float value, std::int32_t bits) {
    // Clamped first: larger values don't fit into an integer.
    const float scaled = value * 32768.0F;
    const auto whole = static_cast<std::int32_t>(scaled > -32768.0F ? std::min(scaled, 32767.0F)
                                                                    : -32768.0F); // Also for a NaN.
    const std::int32_t unit = 1 << (all_bits - bits);
    return from_int16(whole & -unit);
}

float fold_once(float value, float limit) {
    if (value > limit) {
        value = limit - (value - limit);
    }
    if (-value > limit) {
        value = -limit + (-value - limit);
    }
    return value;
}

/// Moves the value by whole periods into the range from -limit up to, but without, limit.
float wrap(float value, float limit) {
    const float period = 2.0F * limit;
    const float place = std::fmod(value + limit, period);
    return (place < 0.0F ? place + period : place) - limit;
}

/// A triangle wave with the slope 1 that passes through zero and turns at the limits.
float triangle(float value, float limit) {
    const float place = wrap(value - limit, 2.0F * limit); // 0 where the wave is at its highest.
    return limit - std::fabs(place);
}

/// The types that are cut off or folded at a limit, with the sound still in its old size.
float limited(std::int32_t type, float value, float limit) {
    switch (type) {
    case Distortion::triangle_fold:
        return std::copysign(std::fabs(triangle(value, limit)), value);
    case Distortion::signed_fold:
        return triangle(value, limit);
    case Distortion::fold_and_overflow:
        return wrap(value < -limit ? -2.0F * limit - value : value, limit);
    default:
        return wrap(value, limit);
    }
}

/// The types that are mixed with the unchanged sound.
float curve(std::int32_t type, float value) {
    const float size = std::fabs(value);
    switch (type) {
    case Distortion::cubic: {
        const float x = std::clamp(value, -2.0F, 2.0F);
        return 1.5F * x - 0.5F * x * x * x;
    }
    case Distortion::sine:
        return std::sin(value);
    case Distortion::fourth_power: {
        const float rest = 1.0F - std::min(size, 1.0F);
        return std::copysign(1.0F - rest * rest * rest * rest, value);
    }
    case Distortion::root:
        return value / std::sqrt(0.25F + value * value);
    default:
        return value / (0.25F + size);
    }
}

} // namespace

constinit const std::array<ControllerInfo, Distortion::controller_count>
    Distortion::controller_info{{
        {"volume", "Volume", "", 0, 256, 128, Scaling::level, Scope::module, 1},
        {"type", "Type",
         "limit/fold/triangle fold/signed triangle fold/fold and overflow/overflow/cubic/sine/"
         "fourth power/root/ratio",
         0, 10, 0, Scaling::numeric, Scope::module, 2},
        {"power", "Power", "", 0, 256, 0, Scaling::level, Scope::module, 3},
        {"bit_depth", "Bit depth", "bits", 1, 16, 16, Scaling::numeric, Scope::module, 4},
        {"frequency", "Frequency", "Hz", 0, 44100, 44100, Scaling::level, Scope::module, 5},
        {"noise", "Noise", "", 0, 256, 0, Scaling::level, Scope::module, 6},
    }};

void Distortion::prepare(const PrepareInfo& info) {
    info_ = info;
    static_cast<void>(begin_again());
}

bool Distortion::begin_again() noexcept {
    hold_time_ = 0;
    held_ = {};
    holding_ = false;
    random_ = Random(info_.seed);
    gain_.set(values_[volume], 0);
    return true;
}

unsigned Distortion::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [this](const Segment& segment) { render(segment); });
    return 2;
}

void Distortion::handle(const Event& event) noexcept {
    if (event.type == EventType::controller) {
        set_controller(event.controller, event.value);
        gain_.set(values_[volume], info_.smoothing_frames);
    }
}

void Distortion::render(const Segment& segment) noexcept {
    const std::int32_t drive = std::min(values_[power], 255);
    const float limit = from_int16((256 - drive) << 7U);
    const float boost = from_int16(32767) * 256.0F / limit;
    const std::int32_t bits = values_[bit_depth];
    const std::int32_t shape = values_[type];
    const float share = static_cast<float>(values_[power]) / 256.0F;
    const float noise_level = static_cast<float>(values_[noise]) / 256.0F / 32768.0F;
    const bool holds = values_[frequency] < full_rate;
    const auto held_rate = static_cast<std::uint32_t>(std::max(values_[frequency], 1));
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        const float gain = gain_.next();
        bool renew = false;
        if (holds) {
            hold_time_ += held_rate;
            renew = !holding_ || hold_time_ >= info_.sample_rate;
            holding_ = true;
            hold_time_ %= info_.sample_rate;
        }
        for (std::size_t c = 0; c < max_channels; ++c) {
            float value = segment.inputs[c][i];
            if (bits < all_bits) {
                value = with_fewer_bits(value, bits);
            }
            if (holds) {
                if (renew) {
                    held_[c] = value;
                }
                value = held_[c];
            }
            if (drive != 0) {
                if (shape <= fold) {
                    if (shape == fold) {
                        value = fold_once(value, limit);
                    }
                    value = std::clamp(value, -limit, limit) * boost / 256.0F;
                } else if (shape < cubic) {
                    value = limited(shape, value, limit) / limit;
                } else {
                    value += (curve(shape, value) - value) * share;
                }
            }
            value = value * gain / 128.0F;
            if (values_[noise] != 0) {
                const auto number = static_cast<std::int32_t>(random_.below(65536)) - 32768;
                value += value * static_cast<float>(number) * noise_level;
            }
            segment.outputs[c][i] = value;
        }
    }
}

} // namespace tracker::modules
