#include "engine/engine.h"
#include "tests/song_writer.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

using namespace tracker;
using namespace tracker::tests;
using engine::Engine;

namespace {

using Sound = std::vector<float>;
constexpr std::size_t frames = 12000;

/// One note, off centre, which goes through modules that the caller chooses. The Generator has
/// slot 1 and the Amplifier 2.
core::Project song_with(std::vector<int> outputs, std::vector<int> amplifier_inputs,
                        std::vector<core::Module> others) {
    auto song =
        make_song({make_output(std::move(outputs)), make_generator({128, 1, 64, 0, 0, 8, 0, 1}),
                   make_effect("Amplifier", {}, std::move(amplifier_inputs))});
    for (auto& module : others) {
        song.modules.emplace_back(std::move(module));
    }
    auto pattern = make_pattern(1, 64);
    cell(pattern, 0, 0) = note(49, 1);
    place(song, std::move(pattern), 0);
    return song;
}

core::Module feedback(std::vector<std::int32_t> controllers, std::vector<int> inputs) {
    return make_effect("Feedback", std::move(controllers), std::move(inputs));
}

std::array<Sound, 2> render(Engine& engine, std::size_t count = frames) {
    std::array<Sound, 2> sound{Sound(count), Sound(count)};
    engine.render(sound[0], sound[1]);
    return sound;
}

std::array<Sound, 2> play(core::Project song, std::uint32_t rate = 44100) {
    Engine engine(std::make_shared<const core::Project>(std::move(song)),
                  {.sample_rate = rate, .smoothing = false});
    engine.start();
    return render(engine);
}

float largest(const Sound& sound) {
    float result = 0.0F;
    for (const float sample : sound) {
        result = std::max(result, std::fabs(sample));
    }
    return result;
}

float difference(const Sound& a, const Sound& b) {
    float result = 0.0F;
    for (std::size_t i = 0; i < a.size(); ++i) {
        result = std::max(result, std::fabs(a[i] - b[i]));
    }
    return result;
}

/// Adds the sound of a while ago, which contains what was added to it before if it goes round.
Sound with_delay(const Sound& dry, std::size_t delay, float level, bool round) {
    auto result = dry;
    for (std::size_t i = delay; i < dry.size(); ++i) {
        result[i] += level * (round ? result : dry)[i - delay];
    }
    return result;
}

} // namespace

TEST_CASE("sound goes round through two Feedback modules in 20 ms") {
    const std::pair<std::uint32_t, std::size_t> rates[]{
        {8000, 160}, {11025, 220}, {44100, 882}, {48000, 960}, {192000, 3840}};
    for (const auto& [rate, delay] : rates) {
        CAPTURE(rate);
        const auto dry = play(song_with({2}, {1}, {}), rate);
        REQUIRE(largest(dry[0]) > 0.1F);
        REQUIRE(difference(dry[0], dry[1]) > 0.05F);
        const auto wet = play(
            song_with({2}, {1, 4}, {feedback({8000, 0}, {2}), feedback({5000, 0}, {3})}), rate);
        for (const std::size_t c : {0U, 1U}) {
            CHECK(difference(wet[c], with_delay(dry[c], delay, 0.4F, true)) < 1e-5F);
        }
    }
}

TEST_CASE("which sound a Feedback module takes and gives") {
    const auto dry = play(song_with({2}, {1}, {}))[0];
    const auto expected = [&](float level) { return with_delay(dry, 882, level, false); };
    const auto left = [&](std::vector<int> outputs, std::vector<core::Module> others) {
        return play(song_with(std::move(outputs), {1}, std::move(others)))[0];
    };
    // A single one is silent, and so is the first of a pair for others.
    CHECK(difference(left({2, 3}, {feedback({10000, 0}, {2})}), dry) == 0.0F);
    CHECK(difference(left({2, 3, 4}, {feedback({10000, 0}, {2}), feedback({5000, 0}, {3})}),
                     expected(0.5F)) < 1e-6F);
    // The second takes only the first of its Feedback modules, and nothing else.
    CHECK(difference(left({2, 5}, {feedback({10000, 0}, {2}), feedback({2000, 0}, {2}),
                                   feedback({5000, 0}, {2, 4, 3})}),
                     expected(0.1F)) < 1e-6F);
    // The first can lead to several.
    CHECK(difference(left({2, 4, 5}, {feedback({10000, 0}, {2}), feedback({5000, 0}, {3}),
                                      feedback({1000, 0}, {3})}),
                     expected(0.6F)) < 1e-6F);
    // Nothing gets through three in a row.
    CHECK(difference(left({2, 5}, {feedback({10000, 0}, {2}), feedback({10000, 0}, {3}),
                                   feedback({10000, 0}, {4})}),
                     dry) == 0.0F);
}

TEST_CASE("a mono Feedback module takes the left channel") {
    const auto dry = play(song_with({2}, {1}, {}));
    for (const bool first : {false, true}) {
        CAPTURE(first);
        const auto wet = play(song_with(
            {4}, {1},
            {feedback({10000, first ? 1 : 0}, {2}), feedback({10000, first ? 0 : 1}, {3})}));
        CHECK(largest(wet[0]) == largest(dry[0]));
        CHECK(difference(wet[0], wet[1]) == 0.0F);
    }
}

TEST_CASE("muting and bypassing Feedback modules") {
    using core::Module;
    const auto pair = [](std::uint32_t first, std::uint32_t second) {
        auto song = song_with({4}, {1}, {feedback({10000, 0}, {2}), feedback({10000, 0}, {3})});
        song.modules[3]->flags |= first;
        song.modules[4]->flags |= second;
        return play(std::move(song))[0];
    };
    const auto normal = pair(0, 0);
    CHECK(largest(normal) > 0.1F);
    // As in SunVox, only the second one can be silenced.
    CHECK(difference(pair(Module::flag_mute, 0), normal) == 0.0F);
    CHECK(difference(pair(Module::flag_bypass, 0), normal) == 0.0F);
    CHECK(largest(pair(0, Module::flag_mute)) == 0.0F);
    CHECK(largest(pair(0, Module::flag_bypass)) == 0.0F);
}

TEST_CASE("a stop clears what is on its way between Feedback modules") {
    auto song = song_with({4}, {1}, {feedback({10000, 0}, {2}), feedback({10000, 0}, {3})});
    std::get<core::Pattern>(song.patterns[0].content).events[0] = {};
    Engine engine(std::make_shared<const core::Project>(std::move(song)), {});
    engine.start();
    engine.note_on(1, 48, 256, 0, Engine::live_note | 1U);
    REQUIRE(largest(render(engine, 3000)[0]) > 0.1F);
    engine.silence();
    CHECK(largest(render(engine)[0]) == 0.0F);
}

TEST_CASE("a loop that grows without end stays finite") {
    auto song = song_with({2}, {1, 4}, {feedback({10000, 0}, {2}), feedback({10000, 0}, {3})});
    song.modules[2]->controllers = {1024};
    Engine engine(std::make_shared<const core::Project>(std::move(song)), {});
    engine.start();
    for (int i = 0; i < 40; ++i) {
        const auto sound = render(engine);
        CHECK(std::ranges::all_of(sound[0], [](float value) { return std::isfinite(value); }));
    }
}
