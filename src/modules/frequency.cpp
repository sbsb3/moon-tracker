// Pitch arithmetic ported from the SunVox 1.3b engine (GET_FREQ, GET_DELTA and g_linear_tab).
// Copyright (C) 2002 - 2008 Alex Zolotov <nightradio@gmail.com>
// BSD-3-Clause; see THIRD_PARTY_NOTICES.md for the notice and PROVENANCE.md for the changes.

#include "modules/frequency.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace tracker::modules {

namespace {

constexpr std::int32_t units_per_octave = 768;
constexpr std::int32_t octaves_up = 11;   // Above pitch 0. More would exceed 32 bits.
constexpr std::int32_t octaves_down = 20; // The frequency is 0 by then.

using OctaveTable = std::array<std::uint32_t, units_per_octave>;

OctaveTable make_octave() {
    OctaveTable table{};
    for (std::size_t i = 0; i < table.size(); ++i) {
        table[i] = static_cast<std::uint32_t>(
            535232.0 * std::exp2(-static_cast<double>(i) / units_per_octave));
    }
    return table;
}

const OctaveTable octave = make_octave();

} // namespace

std::uint32_t steps_per_second(std::int32_t quarter_pitch) noexcept {
    const std::int32_t shifted =
        std::clamp(quarter_pitch, -octaves_up * units_per_octave, octaves_down * units_per_octave) +
        octaves_up * units_per_octave;
    const std::uint32_t value = octave[static_cast<std::size_t>(shifted % units_per_octave)];
    const std::int32_t down = shifted / units_per_octave - octaves_up;
    return down >= 0 ? value >> down : value << -down;
}

std::uint64_t eighth_steps_per_second(std::int32_t quarter_pitch) noexcept {
    constexpr std::int32_t lowest = 40; // Octaves below pitch 0. The frequency is 0 by then.
    const std::int32_t shifted =
        std::clamp(quarter_pitch, -octaves_up * units_per_octave, lowest * units_per_octave) +
        octaves_up * units_per_octave;
    const std::uint64_t value =
        std::uint64_t{octave[static_cast<std::size_t>(shifted % units_per_octave)]} * 8;
    const std::int32_t down = shifted / units_per_octave - octaves_up;
    return down >= 0 ? value >> down : value << -down;
}

std::uint64_t phase_step(std::int32_t pitch, std::uint32_t sample_rate) noexcept {
    const std::uint64_t steps = steps_per_second(pitch / 4);
    // The fraction has 14 significant bits, as in the original.
    const std::uint64_t fraction = ((steps % sample_rate) << 14U) / sample_rate << 2U;
    return (steps / sample_rate) << 16U | fraction;
}

} // namespace tracker::modules
