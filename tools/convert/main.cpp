// Converts songs to our own project format, or to MIDI files.

#include "editor/midi_export.h"
#include "editor/song_import.h"
#include "formats/file_io.h"
#include "formats/project_file.h"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

void print_error(const std::string& text) { std::fputs((text + "\n").c_str(), stderr); }

int fail(const std::string& error) {
    print_error("error: " + error);
    return 1;
}

int run(const std::vector<std::filesystem::path>& arguments) {
    if (arguments.size() != 2) {
        print_error("usage: tracker_convert INPUT OUTPUT\n"
                    "The input is a .sunvox song, a MIDI, XM or MOD file, or a project. "
                    "The output is a project, or a MIDI file if its name ends in .mid.");
        return 2;
    }
    std::error_code ignored;
    if (std::filesystem::equivalent(arguments[0], arguments[1], ignored)) {
        return fail("the output would replace the input");
    }
    const auto file = tracker::formats::read_file(arguments[0]);
    if (!file.error.empty()) {
        return fail(file.error);
    }
    auto song = tracker::editor::read_any_song(file.bytes);
    for (const auto& issue : song.issues) {
        print_error("import: " + issue.message);
    }
    if (!song.value) {
        return fail(song.error);
    }
    if (arguments[1].extension() == ".mid") {
        const auto midi = tracker::editor::midi_from_song(
            std::make_shared<const tracker::core::Project>(std::move(*song.value)));
        for (const auto& note : midi.notes) {
            print_error("export: " + note);
        }
        if (!midi.error.empty()) {
            return fail(midi.error);
        }
        const auto failure =
            tracker::formats::replace_file(arguments[1], tracker::formats::write_midi(midi.file));
        return failure.empty() ? 0 : fail(failure);
    }
    const auto project = tracker::formats::write_project(*song.value);
    if (!project.error.empty()) {
        return fail(project.error);
    }
    const auto error = tracker::formats::replace_file(arguments[1], project.bytes);
    return error.empty() ? 0 : fail(error);
}

} // namespace

#ifdef _MSC_VER
// Plain main would lose file names outside the system code page.
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    try {
        return run(std::vector<std::filesystem::path>(argv + std::min(argc, 1), argv + argc));
    } catch (const std::exception& error) {
        return fail(error.what());
    }
}
