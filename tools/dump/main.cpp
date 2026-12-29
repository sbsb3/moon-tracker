// Prints the contents of a .sunvox or .sunsynth file, or of a project, and lists what isn't
// supported.

#include "dump/dump.h"
#include "formats/file_io.h"
#include "formats/project_file.h"
#include "formats/sunvox_import.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>

namespace {

void print(const std::string& text, std::FILE* stream) {
    std::fwrite(text.data(), 1, text.size(), stream);
}

template <typename T, typename Describe>
int report(const tracker::formats::ImportResult<T>& result, Describe describe) {
    if (result.value) {
        print(describe(*result.value), stdout);
    } else {
        print("error: " + result.error + "\n", stderr);
    }
    if (result.value || !result.issues.empty()) {
        print(tracker::dump::describe(result.issues), stdout);
    }
    return result.value ? 0 : 1;
}

int run(const std::filesystem::path& path, bool with_events) {
    const auto file = tracker::formats::read_file(path);
    if (!file.error.empty()) {
        print("error: " + file.error + "\n", stderr);
        return 1;
    }
    const auto& bytes = file.bytes;
    if (tracker::formats::detect_sunvox_file(bytes) == tracker::formats::SunvoxFileType::module) {
        return report(tracker::formats::import_sunsynth(bytes),
                      [](const auto& module) { return tracker::dump::describe(module); });
    }
    if (tracker::formats::is_project_file(bytes)) {
        if (auto module = tracker::formats::read_module(bytes); module.value) {
            return report(module, [](const auto& contents) {
                return tracker::dump::describe(tracker::formats::SunvoxModuleFile{0, contents});
            });
        }
    }
    return report(tracker::formats::read_song(bytes),
                  [&](const auto& song) { return tracker::dump::describe(song, with_events); });
}

int run(const std::vector<std::filesystem::path>& arguments) {
    const bool with_events = arguments.size() == 2 && arguments[0] == "--events";
    if (arguments.size() != (with_events ? 2U : 1U)) {
        print("usage: tracker_dump [--events] <file.sunvox | file.sunsynth | file.tracker>\n",
              stderr);
        return 2;
    }
    try {
        return run(arguments.back(), with_events);
    } catch (const std::exception& error) {
        print(std::string("error: ") + error.what() + "\n", stderr);
        return 1;
    }
}

} // namespace

#ifdef _MSC_VER
// Plain main would lose file names outside the system code page.
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    return run(std::vector<std::filesystem::path>(argv + 1, argv + argc));
}
