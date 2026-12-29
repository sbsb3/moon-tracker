// Written from the output of SunVox 2.1.4d; see docs/effect-modules.md.

#pragma once

#include "modules/module.h"

#include <algorithm>
#include <array>
#include <cstdint>

namespace tracker::modules {

/// Units of delay times, in the order of SunVox's lists. The first one differs between modules.
enum class DelayUnit : std::uint8_t {
    own,
    milliseconds,
    hertz,
    tick,
    line,
    half_line,
    third_of_line,
    second_44100,
    second_48000,
    frame,
};

/// Where automation of a delay time ends, by its unit.
inline constexpr std::array<std::int32_t, 10> delay_time_maxima{256, 4000, 8192,  256,   256,
                                                                256, 256,  32768, 32768, 32768};
/// What a file can hold is more, whatever the unit is.
inline constexpr std::int32_t highest_delay_time = 32768;

/// True if the length also depends on the song.
[[nodiscard]] constexpr bool follows_tempo(DelayUnit unit) noexcept {
    return unit >= DelayUnit::tick && unit <= DelayUnit::third_of_line;
}

/// The frames of a delay, rounded down. The module's own unit is a part of a second.
[[nodiscard]] constexpr std::uint64_t delay_frames(DelayUnit unit, std::int32_t setting,
                                                   std::uint32_t own_unit,
                                                   std::uint32_t sample_rate,
                                                   const Timing& timing) noexcept {
    const auto value = static_cast<std::uint64_t>(std::max(setting, 0));
    const std::uint64_t rate = sample_rate;
    const std::uint64_t tick = timing.tick_length;
    const std::uint64_t line = tick * timing.ticks_per_line;
    switch (unit) {
    case DelayUnit::own:
        return rate * value / own_unit;
    case DelayUnit::milliseconds:
        return rate * value / 1000;
    case DelayUnit::hertz:
        return rate / std::max<std::uint64_t>(value, 1);
    case DelayUnit::tick:
        return tick * value / 256;
    case DelayUnit::line:
        return line * value / 256;
    case DelayUnit::half_line:
        return line * value / (256 * 2);
    case DelayUnit::third_of_line:
        return line * value / (256 * 3);
    case DelayUnit::second_44100:
        return rate * value / 44100;
    case DelayUnit::second_48000:
        return rate * value / 48000;
    case DelayUnit::frame:
        break;
    }
    return value;
}

} // namespace tracker::modules
