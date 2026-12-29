#pragma once

#include "core/project.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string>

namespace tracker::editor {

struct MadeMetaModule {
    std::optional<std::size_t> slot; ///< Nothing if it isn't possible; the song is then unchanged.
    std::string message;             ///< Why not, or what may sound different. Can be empty.
};

/// Moves modules into the song of a new MetaModule, which takes their place in the links and in the
/// patterns, so that the song sounds the same. docs/metamodule.md says when that is possible. The
/// output is ignored. `songs_outside` is how many songs `project` is inside of.
[[nodiscard]] MadeMetaModule make_metamodule(core::Project& project,
                                             std::span<const std::size_t> slots,
                                             std::size_t songs_outside = 0);

} // namespace tracker::editor
