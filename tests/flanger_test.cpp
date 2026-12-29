// The Flanger against SunVox 2.1.4d, whose figures these are; docs/effect-modules.md says how they
// were measured.

#include "engine/module_factory.h"
#include "formats/sunvox_import.h"
#include "modules/module.h"
#include "tests/sunvox_builder.h"

#include <doctest/doctest.h>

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

enum : std::size_t {
    dry,
    wet,
    feedback,
    delay,
    response,
    speed,
    power,
    shape,
    set_phase,
    unit,
    old_start
};

using Settings = std::vector<std::pair<std::size_t, std::int32_t>>;

constexpr double ramp_step = 1.0 / 8192.0;

/// The delay in every frame, seen by a ramp that goes only through the delay.
std::vector<double> delays(const Settings& settings, std::size_t frames,
                           std::span<const Event> events = {}) {
    const auto module = tracker::engine::create_module("Flanger");
    REQUIRE(module);
    const Settings common{{dry, 0}, {wet, 256}, {feedback, 0}, {response, 256}, {power, 0}};
    for (const auto* list : {&common, &settings}) {
        for (const auto& [number, value] : *list) {
            module->set_controller(number, value);
        }
    }
    module->prepare(
        {.sample_rate = 44100, .max_frames = 65536, .smoothing_frames = 0, .noise = nullptr});
    std::vector<float> input(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        input[i] = static_cast<float>(static_cast<double>(i + 1) * ramp_step);
    }
    std::vector<float> left(frames);
    std::vector<float> right(frames);
    static_cast<void>(module->process({.frames = static_cast<std::uint32_t>(frames),
                                       .timing = {.tick_length = 882 * 256, .ticks_per_line = 6},
                                       .inputs = {input.data(), input.data()},
                                       .outputs = {left.data(), right.data()},
                                       .events = events}));
    CHECK(left == right);
    std::vector<double> result(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        result[i] = static_cast<double>(i + 1) - static_cast<double>(left[i]) / ramp_step;
    }
    return result;
}

} // namespace

TEST_CASE("the Flanger's delay lies between two frames") {
    // The buffer has 689 frames.
    const auto lasts = [](std::int32_t setting) {
        return delays({{delay, setting}, {speed, 0}}, 2000).back();
    };
    CHECK(std::abs(lasts(8) - 5.383) < 0.002);
    CHECK(std::abs(lasts(200) - 134.570) < 0.002);
    CHECK(std::abs(lasts(500) - 336.426) < 0.002);
    CHECK(std::abs(lasts(1000) - 672.852) < 0.002);
}

TEST_CASE("the Flanger begins with its delay and moves to a new one") {
    const std::array changes{
        Event{.type = EventType::controller, .controller = response, .offset = 1000, .value = 1},
        Event{.type = EventType::controller, .controller = delay, .offset = 1100, .value = 900}};
    const auto measured = delays({{delay, 100}, {speed, 0}}, 5000, changes);
    CHECK(std::abs(measured[1050] - 67.285) < 0.002);
    CHECK(std::abs(measured[2000] - 81.331) < 0.002);
    CHECK(std::abs(measured[3000] - 96.954) < 0.002);
    CHECK(std::abs(measured[4000] - 112.576) < 0.002);
}

TEST_CASE("the units of the Flanger's vibrato") {
    // SunVox had been running for a while, so that its steps came later by this many frames.
    struct Case {
        std::int32_t unit;
        std::int32_t speed;
        std::uint32_t late;
        std::array<double, 8> figures; ///< From 500 frames after a note on, 500 frames apart.
    };
    const std::array cases{
        Case{0, 64, 88, {197.818, 230.115, 263.758, 310.857, 340.463, 368.723, 406.402, 429.279}},
        Case{1, 100, 93, {279.906, 388.908, 465.613, 503.293, 500.602, 454.848, 375.451, 264.136}},
        Case{2, 10, 93, {279.906, 388.908, 465.613, 503.293, 500.602, 454.848, 375.451, 264.136}},
        Case{3, 3, 93, {333.734, 461.576, 507.330, 407.748, 255.684, 252.151, 406.402, 507.330}},
        Case{4, 1, 93, {251.646, 333.734, 406.402, 481.762, 504.639, 505.984, 481.762, 407.748}},
        Case{5, 1, 93, {333.734, 461.576, 507.330, 407.748, 255.684, 252.151, 406.402, 507.330}},
        Case{6, 1, 93, {406.676, 507.330, 407.748, 294.709, 481.762, 481.762, 296.055, 406.676}}};
    for (const auto& [in, value, late, figures] : cases) {
        CAPTURE(in);
        const std::array note{
            Event{.type = EventType::note_on, .offset = 1000 - late, .velocity = 256, .note = 1}};
        const auto measured =
            delays({{delay, 500}, {power, 256}, {unit, in}, {speed, value}}, 6000, note);
        for (std::size_t i = 0; i < figures.size(); ++i) {
            CAPTURE(i);
            CHECK(std::abs(measured[1500 + 500 * i - late] - figures[i]) < 0.005);
        }
    }
}

TEST_CASE("where the Flanger's vibrato begins depends on the song's age") {
    // The sine is at its highest after a quarter of a cycle, and 0 at the beginning.
    const Settings settings{{delay, 500}, {power, 256}, {speed, 0}, {shape, 1}, {set_phase, 64}};
    // It stops anywhere in the unit that it heads for, which lasts 0.67 frames.
    const auto highest = [](double value) { return value > 507.99 && value < 508.68; };
    CHECK(highest(delays(settings, 3000).back()));
    auto old = settings;
    old.emplace_back(old_start, 1);
    CHECK(std::abs(delays(old, 3000).back() - 336.426) < 0.002);
    const std::array note{
        Event{.type = EventType::note_on, .offset = 100, .velocity = 256, .note = 1}};
    CHECK(highest(delays(old, 3000, note).back()));

    const auto imported = [](int base_version) {
        tracker::tests::SunvoxBuilder b;
        b.chunk("SVOX").values("VERS", {0x02010400}).values("BVER", {base_version});
        b.values("SFFF", {0x43}).chunk("SEND");
        b.values("SFFF", {0x51}).text("STYP", "Flanger").values("CVAL", {256}).chunk("SEND");
        const auto song = tracker::formats::import_sunvox(b.file());
        REQUIRE(song.value);
        return !song.value->modules.at(1)->data.empty();
    };
    CHECK(imported(0x010902FF));
    CHECK_FALSE(imported(0x01090300));
}
