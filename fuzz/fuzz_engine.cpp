// libFuzzer target that plays whatever the SunVox importer accepts, and edits it meanwhile.

#include "engine/engine.h"
#include "formats/sunvox_import.h"
#include "tests/random_edits.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <random>
#include <span>
#include <utility>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    auto song = tracker::formats::import_sunvox(std::as_bytes(std::span(data, size)));
    if (!song.value) {
        return 0;
    }
    auto project = std::move(*song.value);
    tracker::engine::Engine engine(std::make_shared<const tracker::core::Project>(project),
                                   {.sample_rate = 8000, .loop = true});
    std::mt19937 random(static_cast<std::uint32_t>(size));
    static_cast<void>(engine.song_frames());
    engine.start();
    std::array<float, 500> left{};
    std::array<float, 500> right{};
    for (int block = 0; block < 8; ++block) {
        if (block >= 4) {
            for (int edit = 0; edit < 4; ++edit) {
                tracker::tests::edit_randomly(project, random);
            }
            const auto update =
                engine.prepare_update(std::make_shared<const tracker::core::Project>(project));
            engine.apply(*update);
        }
        engine.render(left, right);
        for (std::size_t i = 0; i < left.size(); ++i) {
            if (!std::isfinite(left[i]) || !std::isfinite(right[i])) {
                std::abort();
            }
        }
    }
    return 0;
}
