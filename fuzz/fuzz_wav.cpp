// libFuzzer target for sound files and XI instruments, and for the sample editor, which gets
// whatever was read.

#include "editor/instrument.h"
#include "formats/sound.h"
#include "formats/xi_reader.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <utility>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace tracker;
    const auto file = std::as_bytes(std::span(data, size));
    if (const auto instrument = formats::read_xi(file); instrument.value) {
        core::Module module;
        editor::write_instrument(module, *instrument.value);
        const auto& samples = instrument.value->samples;
        if (editor::sample_count(module) != samples.size()) {
            std::abort();
        }
        for (std::size_t i = 0; i < samples.size(); ++i) {
            const auto sample = editor::read_sample(module, i);
            if ((sample ? sample->values : std::vector<float>{}) != samples[i].values) {
                std::abort();
            }
        }
        return 0;
    }
    auto sound = formats::read_sound(file);
    if (!formats::is_known_sound(file) && size > 8) {
        // The first bytes choose the format.
        const formats::RawFormat format{
            {data[0] % 9U, (data[1] & 1) != 0, (data[1] & 2) != 0, (data[1] & 4) != 0},
            data[2] % 67U,
            data[3] * 100U,
            data[7]};
        sound = formats::read_raw_sound(file, format);
    }
    if (!sound.value) {
        return 0;
    }
    auto sample = editor::sample_from_sound(std::move(*sound.value));
    for (const float value : sample.values) {
        if (!std::isfinite(value)) {
            std::abort();
        }
    }
    // The first bytes choose an edit.
    const std::size_t first = data[4] % sample.frames();
    static_cast<void>(editor::edit_sample(sample, static_cast<editor::SampleEdit>(data[5] % 7),
                                          first, first + data[6]));
    core::Module module;
    if (!editor::write_sample(module, 0, sample) ||
        editor::read_sample(module, 0)->frames() != sample.frames()) {
        std::abort();
    }
    return 0;
}
