#pragma once

#include "core/project.h"
#include "formats/import_result.h"
#include "formats/xm_reader.h"

namespace tracker::editor {

/// Makes a song of one from FastTracker or ProTracker. It is played through once, so that jumps,
/// loops and what effects remember are resolved. Every instrument becomes a Sampler. The issues say
/// what is left out; see docs/xm-files.md.
[[nodiscard]] formats::ImportResult<core::Project> song_from_xm(const formats::XmSong& file);

} // namespace tracker::editor
