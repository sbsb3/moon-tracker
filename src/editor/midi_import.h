#pragma once

#include "core/project.h"
#include "formats/import_result.h"
#include "formats/midi_file.h"

namespace tracker::editor {

/// Makes a song of a MIDI file, with four lines in a quarter note. Every channel of every track
/// gets a module: a DrumSynth for channel 10, and otherwise a Generator, since the file has no
/// sounds. The issues say what is left out.
[[nodiscard]] formats::ImportResult<core::Project> song_from_midi(const formats::MidiFile& file);

} // namespace tracker::editor
