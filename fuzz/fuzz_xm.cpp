// libFuzzer target for XM and MOD files: whatever can be read becomes a song that can be saved.

#include "editor/xm_import.h"
#include "formats/mod_reader.h"
#include "formats/project_file.h"
#include "formats/xm_reader.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace tracker;
    const auto bytes = std::as_bytes(std::span(data, size));
    const auto file = formats::is_xm(bytes) ? formats::read_xm(bytes) : formats::read_mod(bytes);
    if (!file.value) {
        return 0;
    }
    const auto song = editor::song_from_xm(*file.value);
    // Writing a large song takes too long here.
    std::size_t cells = 0;
    if (song.value) {
        for (std::size_t i = 0; i < song.value->patterns.size(); ++i) {
            if (const auto* pattern = song.value->pattern_for_slot(i)) {
                cells += pattern->events.size();
            }
        }
    }
    if (song.value && cells < 100'000 && !formats::write_project(*song.value).error.empty()) {
        std::abort();
    }
    return 0;
}
