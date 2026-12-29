// Envelope, panning and waveform arithmetic ported from the SunVox 1.3b engine,
// psynth/psynths_generator.cpp and psynth/psynths_kicker.cpp.
// Copyright (C) 2002 - 2008 Alex Zolotov <nightradio@gmail.com>
// BSD-3-Clause; see THIRD_PARTY_NOTICES.md for the notice and PROVENANCE.md for the changes.

#pragma once

#include "modules/module.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace tracker::modules {

/// A controller value that can move to a new setting gradually.
class SmoothValue {
public:
    void set(std::int32_t target, std::uint32_t ramp_frames) noexcept {
        if (ramp_frames == 0) {
            target_ = target;
            left_ = 0;
            value_ = static_cast<float>(target);
        } else if (target != target_) {
            target_ = target;
            left_ = ramp_frames;
            step_ = (static_cast<float>(target) - value_) / static_cast<float>(ramp_frames);
        }
    }
    /// Advances by one frame.
    float next() noexcept {
        if (left_ > 0) {
            --left_;
            value_ = left_ == 0 ? static_cast<float>(target_) : value_ + step_;
        }
        return value_;
    }
    /// True if it has reached its target.
    [[nodiscard]] bool settled() const noexcept { return left_ == 0; }
    [[nodiscard]] std::int32_t target() const noexcept { return target_; }
    /// True if it is zero and stays so.
    [[nodiscard]] bool off() const noexcept { return left_ == 0 && target_ == 0; }

private:
    std::int32_t target_ = 0;
    std::uint32_t left_ = 0; ///< Frames until the value reaches its target.
    float value_ = 0.0F;
    float step_ = 0.0F;
};

[[nodiscard]] constexpr float from_int16(std::int32_t value) noexcept {
    return static_cast<float>(value) / 32768.0F;
}

/// Zero instead of values so small that some processors slow down. For feedback paths.
[[nodiscard]] inline float without_denormals(float value) noexcept {
    return std::fabs(value) < 1.0e-15F ? 0.0F : value;
}

/// Envelopes of the Generator, the Kicker and the SpectraVoice run from 0 to this.
inline constexpr std::uint32_t envelope_max = 1U << 30U;

/// Envelope change per frame. The setting is a time in 1/256 seconds.
[[nodiscard]] constexpr std::uint32_t exact_envelope_step(std::uint32_t sample_rate,
                                                          std::int32_t setting) noexcept {
    const std::uint64_t length =
        std::uint64_t{sample_rate} * static_cast<std::uint32_t>(setting) / 256;
    return length == 0 ? envelope_max : static_cast<std::uint32_t>(envelope_max / length);
}

/// The same in old songs.
[[nodiscard]] constexpr std::uint32_t envelope_step(std::uint32_t sample_rate,
                                                    std::int32_t setting) noexcept {
    const std::uint64_t length =
        std::uint64_t{sample_rate} * static_cast<std::uint32_t>(setting) / 256 / 1024;
    return length == 0 ? envelope_max : static_cast<std::uint32_t>((1U << 20U) / length);
}

/// The drawn waveform of a new Generator or Analog Generator.
inline constexpr std::array<std::int8_t, 32> default_drawing{
    0,   -100, -90, 0,   90, -119, -20, 45, 2,   -20,  111, -23, 2,  -98, 60, 32,
    100, 50,   0,   -50, 65, 98,   50,  32, -90, -120, 100, 90,  59, 21,  0,  54};

inline constexpr std::int32_t pan_center = 128;

/// Gains of both channels for a panning from 0 to twice the centre.
[[nodiscard]] constexpr std::array<std::int32_t, max_channels>
pan_gains(std::int32_t gain, std::int32_t panning) noexcept {
    return {panning > pan_center ? gain * (2 * pan_center - panning) >> 7 : gain,
            panning < pan_center ? gain * panning >> 7 : gain};
}

/// A cubic curve through the middle two of four values (Catmull and Rom).
[[nodiscard]] inline float spline(const std::array<float, 4>& values, float part) {
    const auto [before, first, second, after] = values;
    const float slope = (second - before) * 0.5F;
    const float next_slope = (after - first) * 0.5F;
    const float rise = first - second;
    const float cubic = 2.0F * rise + slope + next_slope;
    const float square = -3.0F * rise - 2.0F * slope - next_slope;
    return ((cubic * part + square) * part + slope) * part + first;
}

/// Triangle wave of 16 steps. The phase has 16 fractional bits.
[[nodiscard]] constexpr float triangle_wave(std::uint64_t phase) noexcept {
    const auto level = static_cast<std::int32_t>((phase & 0x7FFFFU) / 8);
    return from_int16((phase & 0x80000U) == 0 ? level - 32767 : 32767 - level);
}

/// Square wave of 32 steps.
[[nodiscard]] constexpr float square_wave(std::uint64_t phase) noexcept {
    return from_int16((phase & 0x100000U) != 0 ? 32767 : -32767);
}

inline constexpr std::uint64_t triangle_zero = 4U << 16U; ///< Phase where the triangle is zero.

} // namespace tracker::modules
