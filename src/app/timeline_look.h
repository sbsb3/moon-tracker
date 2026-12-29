#pragma once

#include <algorithm>
#include <cstdint>

namespace tracker::app {

/// How the timeline is shown and used.
struct TimelineLook {
    static constexpr std::int32_t max_columns = 256;
    static constexpr std::int32_t max_rows = 32; ///< A supertrack.

    bool snap = true;         ///< Patterns and the cursor stay on the grid.
    std::int32_t columns = 4; ///< Lines from one place of the grid to the next.
    std::int32_t rows = 32;   ///< The same from top to bottom, in 32nds of a supertrack.
    bool vertical = false;    ///< Time runs downwards.
    bool repeat = true;       ///< The song goes on after its last line.

    void set_grid(std::int64_t new_columns, std::int64_t new_rows) {
        columns = static_cast<std::int32_t>(std::clamp<std::int64_t>(new_columns, 1, max_columns));
        rows = static_cast<std::int32_t>(std::clamp<std::int64_t>(new_rows, 1, max_rows));
    }
    /// How far a step along the song goes.
    [[nodiscard]] std::int32_t step() const noexcept { return snap ? columns : 1; }

    bool operator==(const TimelineLook&) const = default;
};

} // namespace tracker::app
