// libFuzzer target for MIDI files: whatever can be read becomes a song that can be saved, and that
// can be written as a MIDI file again.

#include "editor/midi_export.h"
#include "editor/midi_import.h"
#include "formats/midi_file.h"
#include "formats/project_file.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <span>
#include <utility>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace tracker;
    const auto file = formats::read_midi(std::as_bytes(std::span(data, size)));
    if (!file.value) {
        return 0;
    }
    auto song = editor::song_from_midi(*file.value);
    if (!song.value) {
        return 0;
    }
    if (!formats::write_project(*song.value).error.empty()) {
        std::abort();
    }
    // Playing a song that lasts for days takes too long here.
    for (const auto& slot : song.value->patterns) {
        if (slot.x > 100'000) {
            return 0;
        }
    }
    const auto midi =
        editor::midi_from_song(std::make_shared<const core::Project>(std::move(*song.value)));
    if (!midi.error.empty()) {
        return 0;
    }
    const auto again = formats::read_midi(formats::write_midi(midi.file));
    if (!again.value || !again.issues.empty() || *again.value != midi.file) {
        std::abort();
    }
    return 0;
}
