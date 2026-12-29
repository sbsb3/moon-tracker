// The parts of the Reverb that SunVox 1.3b didn't have. The numbers come from SunVox 2.1.4d;
// docs/effect-modules.md says how they were measured.

#include "engine/module_factory.h"
#include "modules/module.h"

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

using namespace tracker::modules;

namespace {

enum : std::size_t { dry, wet, feedback, damp, width, freeze, mode, all_pass, room_size, seed };

using Settings = std::vector<std::pair<std::size_t, std::int32_t>>;
using Stereo = std::array<std::vector<float>, 2>;

std::unique_ptr<Module> make(const Settings& settings) {
    auto module = tracker::engine::create_module("Reverb");
    REQUIRE(module);
    for (const auto& [number, value] : settings) {
        module->set_controller(number, value);
    }
    module->prepare(
        {.sample_rate = 44100, .max_frames = 65536, .smoothing_frames = 0, .noise = nullptr});
    return module;
}

/// What becomes of a click with 1 in the left channel and 0.5 in the right one.
Stereo click(Module& module, std::uint32_t frames, std::span<const Event> events = {}) {
    Stereo input{std::vector<float>(frames), std::vector<float>(frames)};
    Stereo output = input;
    input[0][0] = 1.0F;
    input[1][0] = 0.5F;
    static_cast<void>(module.process({.frames = frames,
                                      .inputs = {input[0].data(), input[1].data()},
                                      .outputs = {output[0].data(), output[1].data()},
                                      .events = events}));
    return output;
}

struct Row {
    std::uint32_t frame;
    float left;
    float right;
};

void check(const Stereo& output, std::span<const Row> rows) {
    for (const auto& row : rows) {
        CAPTURE(row.frame);
        CHECK(output[0][row.frame] == doctest::Approx(row.left).epsilon(0.001));
        CHECK(output[1][row.frame] == doctest::Approx(row.right).epsilon(0.001));
    }
}

std::uint32_t first_sound(const Stereo& output) {
    const auto found =
        std::ranges::find_if(output[0], [](float sample) { return std::fabs(sample) > 1.0e-4F; });
    return static_cast<std::uint32_t>(found - output[0].begin());
}

/// Only the reflections, with a width of a half.
Settings reflections(const Settings& more) {
    Settings settings{{dry, 0}, {wet, 256}, {feedback, 0}, {damp, 256}, {width, 128}};
    settings.insert(settings.end(), more.begin(), more.end());
    return settings;
}

} // namespace

TEST_CASE("a Reverb's room size scales its reflections") {
    constexpr std::array normal{Row{1116, 0.140625F, 0.035156F}, Row{1139, 0.046776F, 0.152319F},
                                Row{1277, 0.140379F, 0.034908F}};
    check(click(*make(reflections({{all_pass, 0}})), 3000), normal);
    constexpr std::array large{Row{2232, 0.140625F, 0.035156F}, Row{2278, 0.046778F, 0.152319F},
                               Row{2712, 0.140303F, 0.034828F}};
    check(click(*make(reflections({{all_pass, 0}, {room_size, 32}})), 3000), large);
    // Nothing is smaller than 1.
    for (const std::int32_t size : {0, 1}) {
        CHECK(first_sound(click(*make(reflections({{all_pass, 0}, {room_size, size}})), 3000)) ==
              69);
    }
    CHECK(first_sound(click(*make(reflections({{all_pass, 0}, {room_size, 128}})), 9000)) == 8928);
}

TEST_CASE("a Reverb's seed gives the same reflections as in SunVox") {
    constexpr std::array rows{Row{656, 0.140625F, 0.035156F}, Row{856, 0.046788F, 0.152322F},
                              Row{900, 0.046758F, 0.152217F}, Row{1286, 0.046667F, 0.151861F}};
    check(click(*make(reflections({{all_pass, 0}, {seed, 1}})), 3000), rows);
}

TEST_CASE("a Reverb's improved all-pass filter") {
    constexpr std::array rows{Row{238, -0.013196F, -0.003318F}, Row{284, -0.004409F, -0.014316F},
                              Row{304, -0.007673F, -0.015119F}};
    check(click(*make(reflections({{all_pass, 2}, {room_size, 4}, {seed, 12345}})), 3000), rows);
}

TEST_CASE("sound in a Reverb survives a change of the room") {
    const auto change = [](std::size_t number, std::int32_t value, std::uint32_t offset) {
        return Event{.type = EventType::controller,
                     .controller = static_cast<std::uint16_t>(number),
                     .offset = offset,
                     .value = value};
    };
    const auto module = make(reflections({{all_pass, 0}}));
    // No line has come to its end yet, so the click is found when the longer ones have.
    const std::array events{change(room_size, 32, 300), change(room_size, 16, 6000),
                            change(room_size, 128, 6001), change(seed, 77, 20000),
                            change(room_size, 0, 30000)};
    const auto output = click(*module, 40000, events);
    CHECK(first_sound(output) == 2232);
    CHECK(std::ranges::all_of(output[0], [](float sample) { return std::fabs(sample) < 2.0F; }));

    // Stopping leaves nothing behind, not even in the parts of a larger room.
    const std::array stop{Event{.type = EventType::stop}, change(room_size, 128, 1)};
    std::vector<float> silence(40000);
    Stereo after{std::vector<float>(40000), std::vector<float>(40000)};
    static_cast<void>(module->process({.frames = 40000,
                                       .inputs = {silence.data(), silence.data()},
                                       .outputs = {after[0].data(), after[1].data()},
                                       .events = stop}));
    CHECK(std::ranges::all_of(after[0], [](float sample) { return sample == 0.0F; }));
}
