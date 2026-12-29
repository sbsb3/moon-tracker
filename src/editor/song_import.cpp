#include "editor/song_import.h"

#include "editor/midi_import.h"
#include "editor/xm_import.h"
#include "formats/midi_file.h"
#include "formats/mod_reader.h"
#include "formats/project_file.h"
#include "formats/xm_reader.h"

#include <optional>
#include <utility>

namespace tracker::editor {

namespace {

/// Makes a song of what was read, with the issues of both steps.
template <typename File, typename Convert>
formats::ImportResult<core::Project> convert(formats::ImportResult<File> file, Convert to_song) {
    if (!file.value) {
        return {std::nullopt, std::move(file.error), std::move(file.issues)};
    }
    auto song = to_song(*file.value);
    song.issues.insert(song.issues.begin(), file.issues.begin(), file.issues.end());
    return song;
}

} // namespace

formats::ImportResult<core::Project> read_any_song(std::span<const std::byte> file) {
    if (formats::is_midi_file(file)) {
        return convert(formats::read_midi(file), song_from_midi);
    }
    if (formats::is_xm(file)) {
        return convert(formats::read_xm(file), song_from_xm);
    }
    // Its mark is in the middle of the file, where others could have the same bytes by chance.
    auto song = formats::read_song(file);
    if (!song.value && formats::is_mod(file)) {
        return convert(formats::read_mod(file), song_from_xm);
    }
    return song;
}

} // namespace tracker::editor
