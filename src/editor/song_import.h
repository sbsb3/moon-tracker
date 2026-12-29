#pragma once

#include "core/project.h"
#include "formats/import_result.h"

#include <cstddef>
#include <span>

namespace tracker::editor {

/// Reads a song in our own format or SunVox's, or one that is a MIDI, XM or MOD file.
[[nodiscard]] formats::ImportResult<core::Project> read_any_song(std::span<const std::byte> file);

} // namespace tracker::editor
