// libFuzzer target for the SunVox importer and the dump that prints its result.

#include "dump/dump.h"
#include "formats/sunvox_import.h"

#include <cstddef>
#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const auto file = std::as_bytes(std::span(data, size));
    if (const auto song = tracker::formats::import_sunvox(file); song.value) {
        static_cast<void>(tracker::dump::describe(*song.value, true));
    }
    if (const auto module = tracker::formats::import_sunsynth(file); module.value) {
        static_cast<void>(tracker::dump::describe(*module.value));
    }
    return 0;
}
