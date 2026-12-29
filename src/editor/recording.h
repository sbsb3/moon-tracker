#pragma once

#include "core/project.h"
#include "engine/performance.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

/// Turns what was played live into a pattern.
namespace tracker::editor {

struct RecordOptions {
    /// Patterns begin at a multiple of this many lines if they are fitted to the grid.
    static constexpr std::int64_t grid = 32;

    bool fit_to_grid = true;
    /// Without the delay effects 40 to 5F: everything is moved to the nearest line, and only one
    /// change of a controller remains on each.
    bool quantize_notes = false;
    bool quantize_controllers = false;
    std::int64_t grid_lines = grid; ///< Another multiple. At least 1.

    bool operator==(const RecordOptions&) const = default;
};

struct Recorded {
    std::optional<std::size_t> slot; ///< Of the new pattern, if there is one.
    std::size_t notes = 0;
    std::size_t changes = 0; ///< Of controllers.
    std::size_t left_out = 0;
};

/// Velocity as patterns have it, from 0 to 256. The highest is the default, and is left out.
[[nodiscard]] std::uint8_t pattern_velocity(std::int32_t velocity) noexcept;

/// Adds a pattern with these events, in the row of the timeline at `y` or in the next one below
/// that is free at the time. Notes that are still held end at the line `end`. What happens at a
/// time between two lines gets a delay effect, to within 1/64 of a line, or to the
/// nearest tick if the song's delays only last whole ones. A note always lasts until
/// the line after the one where it began.
///
/// Every note has a cell of its own, and so does each controller; changes of a controller during
/// the same tick become one.
Recorded add_recording(core::Project& project, std::span<const engine::Performed> events,
                       std::int64_t end, std::int32_t ticks_per_line, std::int32_t y,
                       const RecordOptions& options, std::uint32_t icon_seed);

} // namespace tracker::editor
