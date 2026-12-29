#pragma once

#include "core/metamodule.h"
#include "core/project.h"
#include "formats/import_result.h"

#include <cstdint>
#include <string_view>

namespace tracker::formats {

/// Whether the roadmap covers a module type up to Phase 3, which is what SunVox 1.3b had.
[[nodiscard]] bool is_planned_module(std::string_view type) noexcept;

/// Songs inside modules are checked too, unless a reader is told otherwise.
inline constexpr std::uint32_t check_all_songs = core::metamodule::max_songs - 1;

/// Reports links, clones and events that lead nowhere, and effects that aren't supported. These
/// need the whole project, so they have no file position. Then does the same for songs inside
/// modules, down to `levels` deep.
void check_project(const core::Project& project, IssueList& issues, std::uint32_t levels);

/// Reports what is wrong with the song inside a module, if there is one.
void check_song_inside(const core::Module& module, IssueList& issues, std::uint32_t levels);

} // namespace tracker::formats
