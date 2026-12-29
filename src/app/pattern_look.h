#pragma once

#include <algorithm>
#include <cstdint>

namespace tracker::app {

/// How the pattern editor shows a pattern.
struct PatternLook {
    static constexpr std::int32_t min_percent = 50;
    static constexpr std::int32_t max_percent = 200;

    std::int32_t percent = 100;  ///< Size of the text, compared with the rest of the interface.
    bool controls = true;        ///< Shows the columns for controllers, effects and their values.
    bool hexadecimal = false;    ///< Numbers of lines and tracks, also in the timeline.
    std::int32_t first_line = 0; ///< The number of the first one: 0 or 1. Effects count from 0.

    void set_percent(std::int64_t value) {
        percent =
            static_cast<std::int32_t>(std::clamp<std::int64_t>(value, min_percent, max_percent));
    }
    bool operator==(const PatternLook&) const = default;
};

} // namespace tracker::app
