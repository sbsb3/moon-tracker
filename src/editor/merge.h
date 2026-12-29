#pragma once

#include "core/project.h"

#include <cstdint>
#include <string>
#include <vector>

namespace tracker::editor {

struct Merged {
    bool done = false;                 ///< If not, there wasn't enough room; nothing has changed.
    std::vector<std::size_t> patterns; ///< The new ones.
    std::vector<std::size_t> modules;
    std::vector<std::string> notes; ///< Why the two may sound different than apart.
};

/// Adds the patterns and modules of another song, which begins at `line`. Its patterns go into rows
/// of their own below the others, and its modules get new numbers. What was linked to its output
/// is linked to that of `project`. Tempo, volume and the like stay those of `project`.
[[nodiscard]] Merged merge_project(core::Project& project, const core::Project& other,
                                   std::int32_t line);

} // namespace tracker::editor
