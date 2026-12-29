#pragma once

#include "core/project.h"
#include "formats/midi_file.h"

#include <memory>
#include <string>
#include <vector>

namespace tracker::editor {

struct MidiExport {
    formats::MidiFile file;
    std::string error;              ///< Not empty if there is nothing to write.
    std::vector<std::string> notes; ///< What the file leaves out.
};

/// Plays the patterns of a song, without sound, and writes down the notes for each module. Muted
/// patterns and modules are left out. Volume and panning go along; other controllers don't.
[[nodiscard]] MidiExport midi_from_song(const std::shared_ptr<const core::Project>& project);

} // namespace tracker::editor
