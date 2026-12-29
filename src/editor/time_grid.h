#pragma once

#include "core/project.h"

#include <cstdint>
#include <vector>

/// Which lines of a pattern an editor points out.
namespace tracker::editor {

struct TimeGrid {
    std::uint32_t beat = 4; ///< In lines.
    std::uint32_t bar = 4;  ///< In beats; 0 for no bars.

    bool operator==(const TimeGrid&) const = default;
};

enum class LineMark : std::uint8_t { none, beat, bar };

/// The grid of a song, always within the limits.
[[nodiscard]] TimeGrid grid_of(const core::Project& project);
/// A mark for every line. Effect 0F with F001 to F020 and F100 to F120 changes the grid from its
/// line on; lines count from the start of the pattern.
[[nodiscard]] std::vector<LineMark> line_marks(const core::Pattern& pattern, TimeGrid grid);

} // namespace tracker::editor
