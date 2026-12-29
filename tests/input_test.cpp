#include "engine/engine.h"
#include "engine/player.h"
#include "tests/allocation_counter.h"
#include "tests/metamodule_data.h"
#include "tests/song_writer.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <random>
#include <span>
#include <utility>
#include <vector>

using namespace tracker;
using namespace tracker::tests;
using engine::Engine;
using engine::Player;

namespace {

struct Stereo {
    explicit Stereo(std::size_t frames, float l = 0.0F, float r = 0.0F)
        : left(frames, l), right(frames, r) {}
    std::vector<float> left;
    std::vector<float> right;

    bool operator==(const Stereo&) const = default;
};

std::shared_ptr<const core::Project> song(std::vector<std::int32_t> controllers) {
    auto result = make_song({make_output({1}), make_synth("Input", std::move(controllers))});
    result.global_volume = 256; // Leaves the sound as it is.
    return std::make_shared<const core::Project>(std::move(result));
}

Stereo hear(Engine& engine, const Stereo& outside, std::size_t block = 100000) {
    Stereo result(outside.left.size());
    for (std::size_t done = 0; done < outside.left.size();) {
        const auto frames = std::min(block, outside.left.size() - done);
        engine.surround({.outside = {outside.left.data() + done, outside.right.data() + done}}, 0);
        engine.render(std::span(result.left).subspan(done, frames),
                      std::span(result.right).subspan(done, frames));
        done += frames;
    }
    engine.surround({}, 0);
    return result;
}

Stereo noise(std::size_t frames) {
    Stereo result(frames);
    std::mt19937 random(1);
    for (std::size_t i = 0; i < frames; ++i) {
        result.left[i] = static_cast<float>(random() % 2001) / 1000.0F - 1.0F;
        result.right[i] = static_cast<float>(random() % 2001) / 1000.0F - 1.0F;
    }
    return result;
}

} // namespace

TEST_CASE("an Input module plays sound from outside as SunVox does") {
    struct Case {
        std::vector<std::int32_t> controllers;
        float left;
        float right;
    };
    // From SunVox 2.1.4d, which got 0.25 on the left and 0.5 on the right.
    for (const auto& [controllers, left, right] : {
             Case{{}, 0.25F, 0.25F},
             Case{{0, 0}, 0.0F, 0.0F},
             Case{{100, 0}, 0.09765625F, 0.09765625F},
             Case{{300, 0}, 0.29296875F, 0.29296875F},
             Case{{1024, 0}, 1.0F, 1.0F},
             Case{{100, 1}, 0.09765625F, 0.1953125F},
             Case{{256, 1}, 0.25F, 0.5F},
             Case{{300, 1}, 0.29296875F, 0.5859375F},
             Case{{1024, 1}, 1.0F, 2.0F},
         }) {
        Engine engine(song(controllers), {.smoothing = false});
        CHECK((hear(engine, Stereo(1000, 0.25F, 0.5F)) == Stereo(1000, left, right)));
        CHECK((hear(engine, Stereo(0)) == Stereo(0)));
    }
}

TEST_CASE("sound from outside arrives without a delay, whatever the size of the blocks") {
    const auto outside = noise(5000);
    for (const std::size_t block : {1U, 7U, 64U, 919U, 5000U}) {
        CAPTURE(block);
        Engine engine(song({256, 1}), {.smoothing = false});
        engine.start();
        CHECK((hear(engine, outside, block) == outside));
    }
}

TEST_CASE("the volume of an Input module changes smoothly, also through an update") {
    std::vector<Stereo> results;
    for (const std::size_t block : {1U, 50U, 3000U}) {
        Engine engine(song({256, 1}), {});
        const Stereo ones(3000, 1.0F, 1.0F);
        CHECK((hear(engine, ones, block) == ones));
        const auto update = engine.prepare_update(song({0, 1}));
        engine.apply(*update);
        auto& result = results.emplace_back(hear(engine, ones, block));
        float step = 0.0F;
        for (std::size_t i = 1; i < 3000; ++i) {
            step = std::max(step, std::fabs(result.left[i] - result.left[i - 1]));
        }
        CHECK(step < 0.05F);
        CHECK(result.left.back() == 0.0F);
        CHECK((result == results.front()));
    }
}

TEST_CASE("what isn't a number doesn't get through an Input module") {
    Engine engine(song({}), {});
    const float bad = std::numeric_limits<float>::quiet_NaN();
    const float infinite = std::numeric_limits<float>::infinity();
    CHECK((hear(engine, Stereo(500, bad, infinite)) == Stereo(500)));
    CHECK((hear(engine, Stereo(500, 1.0F, infinite)) == Stereo(500, 1.0F, 1.0F)));
}

TEST_CASE("an Input module inside a MetaModule is silent") {
    auto inside = *song({256, 1});
    auto outer = make_song({make_output({1}), make_metamodule(inside, {})});
    Engine engine(std::make_shared<const core::Project>(std::move(outer)), {});
    CHECK((hear(engine, Stereo(2000, 0.5F, 0.5F)) == Stereo(2000)));
    CHECK(engine.issues().size() == 1);
}

TEST_CASE("a player passes sound on for one block") {
    Player player(song({256, 1}), {.smoothing = false});
    const auto outside = noise(300);
    Stereo result(300);
    const auto render = [&] {
        const auto before = thread_allocation_count();
        player.render(result.left, result.right);
        CHECK(thread_allocation_count() == before);
    };
    player.hear(outside.left, outside.right);
    render();
    CHECK((result == outside));
    render(); // The buffer may be gone by now.
    CHECK((result == Stereo(300)));
    player.hear(std::span(outside.left).first(299), outside.right); // Too short.
    render();
    CHECK((result == Stereo(300)));
    player.hear({}, {});
    render();
    CHECK((result == Stereo(300)));
}
