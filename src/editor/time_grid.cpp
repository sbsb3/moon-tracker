#include "editor/time_grid.h"

#include <algorithm>
#include <cstddef>

namespace tracker::editor {

namespace {

constexpr std::uint32_t longest = core::Project::max_grid;
constexpr std::uint8_t tempo_effect = 0x0F;

} // namespace

TimeGrid grid_of(const core::Project& project) {
    return {.beat = std::clamp(project.grid_beat, 1U, longest),
            .bar = std::min(project.grid_bar, longest)};
}

std::vector<LineMark> line_marks(const core::Pattern& pattern, TimeGrid grid) {
    std::vector<LineMark> marks(pattern.lines);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        for (std::uint32_t track = 0; track < pattern.tracks; ++track) {
            const auto event = pattern.event_at(track, line);
            if (event.effect != tempo_effect) {
                continue;
            }
            if (event.value > 0xF000 && event.value <= 0xF000 + longest) {
                grid.beat = event.value - 0xF000U;
            } else if (event.value >= 0xF100 && event.value <= 0xF100 + longest) {
                grid.bar = event.value - 0xF100U;
            }
        }
        if (line % grid.beat == 0) {
            const bool bar = grid.bar != 0 && line / grid.beat % grid.bar == 0;
            marks[line] = bar ? LineMark::bar : LineMark::beat;
        }
    }
    return marks;
}

} // namespace tracker::editor
