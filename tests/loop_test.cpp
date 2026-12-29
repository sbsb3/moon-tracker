// The Loop against SunVox 2.1.4d, whose figures these are; docs/effect-modules.md says how they
// were measured.

#include "editor/module_types.h"
#include "engine/module_factory.h"
#include "formats/sunvox_import.h"
#include "modules/module.h"
#include "tests/sunvox_builder.h"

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

enum : std::size_t { volume, length, stereo, repeats, mode, unit, longest, on_note, old_range };

using Settings = std::vector<std::pair<std::size_t, std::int32_t>>;

constexpr Timing timing{.tick_length = 882 * 256, .ticks_per_line = 6};

std::unique_ptr<Module> make(const Settings& settings) {
    auto module = tracker::engine::create_module("Loop");
    REQUIRE(module);
    for (const auto& [number, value] : settings) {
        module->set_controller(number, value);
    }
    module->prepare(
        {.sample_rate = 44100, .max_frames = 65536, .smoothing_frames = 0, .noise = nullptr});
    return module;
}

std::vector<float> run(Module& module, const std::vector<float>& input,
                       std::span<const Event> events = {}) {
    std::array<std::vector<float>, 2> output{std::vector<float>(input.size()),
                                             std::vector<float>(input.size())};
    static_cast<void>(module.process({.frames = static_cast<std::uint32_t>(input.size()),
                                      .timing = timing,
                                      .inputs = {input.data(), input.data()},
                                      .outputs = {output[0].data(), output[1].data()},
                                      .events = events}));
    CHECK(output[0] == output[1]);
    return output[0];
}

/// A signal whose frame n has the value n + 1, in units of 1/4096.
std::vector<float> ramp(std::size_t frames) {
    std::vector<float> result(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        result[i] = static_cast<float>(i + 1) / 4096.0F;
    }
    return result;
}

/// Frames with the number that is expected there.
using Figures = std::vector<std::pair<std::size_t, double>>;

void check(const Settings& settings, const std::vector<Event>& events, const Figures& figures) {
    const auto module = make(settings);
    const auto output = run(*module, ramp(600), events);
    for (const auto& [frame, value] : figures) {
        CAPTURE(frame);
        CHECK(std::abs(static_cast<double>(output[frame]) * 4096.0 - value) < 0.002);
    }
}

Event change(std::size_t controller, std::int32_t value, std::uint32_t offset) {
    return {.type = EventType::controller,
            .controller = static_cast<std::uint16_t>(controller),
            .offset = offset,
            .value = value};
}

Event played(std::uint32_t offset) {
    return {.type = EventType::note_on, .offset = offset, .velocity = 256, .note = 1};
}

/// 441 Hz, which is 100 frames, and two repeats.
const Settings short_loop{{unit, 6}, {length, 441}, {repeats, 2}};

Settings with(Settings settings, std::size_t number, std::int32_t value) {
    settings.emplace_back(number, value);
    return settings;
}

/// How many frames pass before the first repeat.
std::size_t frames_of(std::int32_t in, std::int32_t setting, std::int32_t seconds = 4) {
    const auto module =
        make({{unit, in}, {length, setting}, {repeats, 1}, {longest, seconds}, {mode, 1}});
    const auto input = ramp(60000);
    const auto output = run(*module, input);
    std::size_t i = 0;
    while (i < input.size() && output[i] == input[i]) {
        ++i;
    }
    return i;
}

} // namespace

TEST_CASE("the Loop repeats what it recorded and fades between the pieces") {
    // The second recording begins at frame 300, with the end of the last repeat.
    check(short_loop, {},
          {{0, 1.0},
           {99, 100.0},
           {100, 100.0},
           {101, 98.086},
           {120, 64.203},
           {143, 45.312},
           {144, 45.0},
           {199, 100.0},
           {220, 64.203},
           {250, 51.0},
           {300, 100.0},
           {301, 103.945},
           {320, 200.141},
           {350, 351.0}});
    // Short pieces fade over half their length.
    check({{unit, 6}, {length, 4410}, {repeats, 2}}, {},
          {{10, 10.0},
           {11, 8.406},
           {12, 7.211},
           {13, 6.414},
           {14, 6.016},
           {15, 6.0},
           {31, 14.383},
           {35, 36.0}});
}

TEST_CASE("the Loop's ping-pong mode turns round without a fade") {
    check(with(short_loop, mode, 1), {},
          {{99, 100.0},
           {100, 100.0},
           {101, 99.0},
           {143, 57.0},
           {199, 1.0},
           {200, 1.0},
           {220, 21.0},
           {299, 100.0},
           {301, 103.945}});
}

TEST_CASE("a note restarts the Loop, or only its current repeat") {
    check(short_loop, {played(150)},
          {{149, 50.0}, {150, 151.0}, {249, 250.0}, {251, 248.086}, {300, 201.0}});
    check(with(short_loop, on_note, 1), {played(150)},
          {{149, 50.0}, {150, 100.0}, {160, 79.836}, {200, 51.0}, {300, 51.0}, {400, 401.0}});
}

TEST_CASE("a new length counts at once in the Loop") {
    check(short_loop, {change(length, 882, 50)},
          {{50, 51.0}, {99, 100.0}, {100, 100.0}, {101, 98.125}});
    check(with(short_loop, mode, 1), {change(length, 882, 150)},
          {{149, 51.0}, {150, 50.0}, {174, 26.0}, {199, 1.0}, {201, 2.0}});
}

TEST_CASE("the Loop's units") {
    // A line has 5292 frames.
    CHECK(frames_of(0, 0) == 1);
    CHECK(frames_of(0, 5) == 206);
    CHECK(frames_of(0, 77) == 3183);
    CHECK(frames_of(0, 256) == 10584);
    CHECK(frames_of(1, 3) == 15876);
    CHECK(frames_of(2, 3) == 7938);
    CHECK(frames_of(3, 2) == 3528);
    CHECK(frames_of(4, 32) == 28224);
    CHECK(frames_of(5, 160) == 7056);
    CHECK(frames_of(6, 0) == 44100);
    CHECK(frames_of(6, 288) == 153);
    CHECK(frames_of(1, 40, 1) == 44100); // Stops at the longest length.
}

TEST_CASE("the Loop waits for a sound, and 128 repeats never end") {
    const auto module = make({{unit, 6}, {length, 441}, {repeats, 128}});
    std::vector<float> input(40000, 0.0F);
    input[1050] = 0.5F;
    input[2000] = 0.25F; // Too late to be recorded.
    const auto output = run(*module, input);
    CHECK(output[1050] == 0.5F);
    // The first frame of a repeat is that at the end, so look for silence there instead.
    CHECK(std::count(output.begin(), output.end(), 0.25F) == 0);
    CHECK(std::ranges::count_if(output.begin() + 39900, output.end(),
                                [](float value) { return value != 0.0F; }) == 0);

    const auto second = make({{unit, 6}, {length, 441}, {repeats, 128}, {mode, 1}});
    const auto turned = run(*second, input);
    CHECK(turned[1050] == 0.5F);
    CHECK(turned[1249] == 0.5F); // Backward.
    CHECK(turned[1250] == 0.5F); // Forward.
    CHECK(turned[39850] == 0.5F);
    CHECK(turned[39849] == 0.5F);
}

TEST_CASE("the range of the Loop's length depends on the unit and on the song's age") {
    const auto automated = [](std::int32_t in, bool old) {
        const auto module = make({{unit, in}, {old_range, old ? 1 : 0}});
        const std::array event{
            Event{.type = EventType::controller, .controller = length, .automation = 0x8000}};
        static_cast<void>(run(*module, ramp(1), event));
        return module->controller(length);
    };
    CHECK(automated(0, false) == 256);
    CHECK(automated(1, false) == 8192);
    CHECK(automated(6, false) == 8192);
    CHECK(automated(6, true) == 256);
}

TEST_CASE("the importer tells old Loops from new ones") {
    const auto highest = [](int base_version) {
        tracker::tests::SunvoxBuilder b;
        b.chunk("SVOX").values("VERS", {0x02010400}).values("BVER", {base_version});
        b.values("SFFF", {0x43}).chunk("SEND");
        b.values("SFFF", {0x51}).text("STYP", "Loop");
        for (const int value : {256, 1000, 1, 3, 0, 5}) {
            b.values("CVAL", {value});
        }
        b.chunk("SEND");
        const auto song = tracker::formats::import_sunvox(b.file());
        REQUIRE(song.value);
        const auto& module = *song.value->modules.at(1);
        const auto shown = tracker::editor::module_type_of(module);
        REQUIRE(shown);
        const auto& info = shown->controllers[length];
        CHECK(tracker::editor::controller_value(module, info) == 1000);
        return info.max;
    };
    CHECK(highest(0x0200FFFF) == 256);
    CHECK(highest(0x02010000) == 8192);
}
