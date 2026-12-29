// The LFO against SunVox 2.1.4d, whose figures these are; docs/effect-modules.md says how they were
// measured.

#include "editor/module_tools.h"
#include "editor/module_types.h"
#include "engine/module_factory.h"
#include "formats/sunvox_import.h"
#include "modules/module.h"
#include "tests/metamodule_data.h"
#include "tests/song_writer.h"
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

using namespace tracker;
using namespace tracker::modules;

namespace {

enum : std::size_t {
    volume,
    type,
    power,
    frequency,
    shape,
    set_phase,
    mono,
    unit,
    duty_cycle,
    generator,
    scale,
    smooth,
    quality,
    transpose,
    finetune,
    old_range
};

using Settings = std::vector<std::pair<std::size_t, std::int32_t>>;
using Stereo = std::array<std::vector<float>, 2>;

std::unique_ptr<Module> make(const Settings& settings) {
    auto module = engine::create_module("LFO");
    REQUIRE(module);
    for (const auto& [number, value] : settings) {
        module->set_controller(number, value);
    }
    module->prepare(
        {.sample_rate = 44100, .max_frames = 65536, .smoothing_frames = 0, .noise = nullptr});
    return module;
}

Stereo run(Module& module, std::uint32_t frames, std::span<const Event> events = {},
           std::array<float, 2> level = {0.0F, 0.0F}) {
    const Stereo input{std::vector<float>(frames, level[0]), std::vector<float>(frames, level[1])};
    Stereo output{std::vector<float>(frames), std::vector<float>(frames)};
    static_cast<void>(
        module.process({.frames = frames,
                        .timing = {.tick_length = 225792, .ticks_per_line = 6}, // 125 BPM.
                        .inputs = {input[0].data(), input[1].data()},
                        .outputs = {output[0].data(), output[1].data()},
                        .events = events}));
    return output;
}

bool near(float value, double expected, double tolerance) {
    return std::abs(static_cast<double>(value) - expected) <= tolerance;
}

} // namespace

TEST_CASE("the waves of the LFO are those of SunVox") {
    struct Row {
        Settings settings;
        std::array<std::array<double, 2>, 3> levels; ///< At frames 3, 350 and 1200.
    };
    const std::array rows{
        Row{{{shape, 0}, {type, 1}, {unit, 1}, {frequency, 50}, {set_phase, 20}},
            {{{0.06107, 0.739459}, {0.458751, 0.998296}, {0.859407, 0.152399}}}},
        Row{{{shape, 1}, {unit, 1}, {frequency, 50}, {duty_cycle, 40}, {power, 200}},
            {{{0.727844, 0.727844}, {0.714722, 0.714722}, {1.0, 1.0}}}},
        Row{{{shape, 2}, {type, 1}, {unit, 2}, {frequency, 100}, {power, 128}},
            {{{0.500228, 0.999772}, {0.68229, 0.81771}, {0.795165, 0.704835}}}},
        Row{{{shape, 3}, {unit, 1}, {frequency, 50}},
            {{{0.652177, 0.652177}, {0.15873, 0.15873}, {0.544218, 0.544218}}}},
        Row{{{shape, 4}, {unit, 1}, {frequency, 50}, {set_phase, 250}, {volume, 128}},
            {{{0.011038, 0.011038}, {0.432354, 0.432354}, {0.23961, 0.23961}}}},
        Row{{{shape, 6}, {type, 1}, {unit, 7}, {frequency, 24}},
            {{{0.991111, 0.008889}, {0.037078, 0.962922}, {0.555697, 0.444303}}}},
        Row{{{shape, 2}, {unit, 1}, {frequency, 50}, {quality, 1}},
            {{{0.000015, 0.000015}, {0.227356, 0.227356}, {0.981903, 0.981903}}}},
        Row{{{shape, 2}, {unit, 1}, {frequency, 50}, {quality, 2}, {mono, 1}, {type, 1}},
            {{{0.000061, 0.000061}, {0.22876, 0.22876}, {0.980835, 0.980835}}}},
        Row{{{shape, 3},
             {unit, 2},
             {frequency, 9},
             {scale, 150},
             {transpose, 135},
             {finetune, 300},
             {smooth, 0}},
            {{{0.00139, 0.00139}, {0.162135, 0.162135}, {0.55589, 0.55589}}}}};
    for (std::size_t i = 0; i < rows.size(); ++i) {
        CAPTURE(i);
        auto settings = rows[i].settings;
        settings.emplace_back(generator, 1);
        const auto output = run(*make(settings), 1300);
        constexpr std::array<std::size_t, 3> frames{3, 350, 1200};
        for (std::size_t k = 0; k < frames.size(); ++k) {
            // A square has its edges in larger steps in SunVox.
            CHECK(near(output[0][frames[k]], rows[i].levels[k][0], 1.0e-4));
            CHECK(near(output[1][frames[k]], rows[i].levels[k][1], 1.0e-4));
        }
    }
}

TEST_CASE("the units of the LFO's frequency") {
    const auto period = [](std::int32_t in, std::int32_t value) {
        const auto wave =
            run(*make({{generator, 1}, {shape, 1}, {smooth, 0}, {unit, in}, {frequency, value}}),
                60000);
        std::vector<std::size_t> rising;
        for (std::size_t i = 1; i < wave[0].size(); ++i) {
            if (wave[0][i] > wave[0][i - 1]) {
                rising.push_back(i);
            }
        }
        REQUIRE(rising.size() > 1);
        return static_cast<double>(rising.back() - rising.front()) /
               static_cast<double>(rising.size() - 1);
    };
    const auto check = [&](std::int32_t in, std::int32_t value, double expected) {
        CAPTURE(in);
        CAPTURE(value);
        CHECK(std::abs(period(in, value) - expected) < 0.05);
    };
    check(0, 256, 11025.0);
    check(1, 100, 4410.0);
    check(2, 64, 689.0625);
    check(3, 2, 1764.0);
    check(4, 1, 5292.0);
    check(5, 1, 2646.0);
    check(6, 1, 1764.0);
    check(7, 64, 66.966);
    check(8, 6450, 65.06);
    check(7, 200, 2.0); // Never above half the sample rate.
}

TEST_CASE("the LFO changes the sound that it gets") {
    const Settings settings{{type, 1}, {shape, 3}, {unit, 1}, {frequency, 50}, {smooth, 0}};
    const auto wave = run(*make(settings), 2000, {}, {0.5F, -0.25F});
    const double x = 1000 / 2205.0;
    CHECK(near(wave[0][1000], 0.5 * x, 1.0e-6));
    CHECK(near(wave[1][1000], -0.25 * (1.0 - x), 1.0e-6));
    auto in_mono = settings;
    in_mono.emplace_back(mono, 1);
    const auto same = run(*make(in_mono), 2000, {}, {0.5F, -0.25F});
    CHECK(same[0] == wave[0]);
    CHECK(same[1] == wave[0]);
}

TEST_CASE("notes and volumes don't stop the LFO's clock") {
    const Settings settings{{generator, 1}, {shape, 3},      {unit, 1},
                            {smooth, 0},    {frequency, 50}, {set_phase, 64}};
    const std::array events{
        Event{.type = EventType::note_on, .offset = 500},
        Event{.type = EventType::note_off, .offset = 700},
        Event{.type = EventType::controller, .controller = volume, .offset = 800, .value = 0},
        Event{.type = EventType::controller, .controller = volume, .offset = 900, .value = 256}};
    const auto wave = run(*make(settings), 1000, events)[0];
    CHECK(near(wave[499], 0.25 + 499 / 2205.0, 1.0e-6));
    CHECK(near(wave[500], 0.25, 1.0e-6));
    CHECK(wave[850] == 0.0F);
    CHECK(near(wave[950], 0.25 + 450 / 2205.0, 1.0e-6));
}

TEST_CASE("the random waves of the LFO") {
    const Settings common{{generator, 1}, {unit, 1}, {frequency, 10}, {smooth, 0}};
    auto steps = common;
    steps.emplace_back(shape, 5);
    const auto held = run(*make(steps), 44100)[0];
    CHECK(held[10] == 0.0F); // The first cycle has no number yet, as in SunVox.
    CHECK(held[400] == 0.0F);
    CHECK(held[450] == held[850]);
    CHECK(held[450] != held[10]);
    CHECK(held[450] != held[950]);
    const auto [low, high] = std::ranges::minmax(held);
    CHECK(low >= 0.0F);
    CHECK(low < 0.2F);
    CHECK(high > 0.8F);
    CHECK(high <= 1.0F);
    auto lines = common;
    lines.emplace_back(shape, 7);
    const auto moving = run(*make(lines), 44100)[0];
    for (std::size_t i = 1; i < moving.size(); ++i) {
        REQUIRE(std::abs(moving[i] - moving[i - 1]) < 1.1F / 441.0F);
    }
    CHECK(moving[440] == 0.0F);
    CHECK(near(moving[881], held[450], 0.01)); // On its way to the number that the other one holds.
}

TEST_CASE("automation of the LFO's frequency depends on the unit and on the song's age") {
    // Seen by the period of a square in Hz/64: 256 lasts 11025 frames, 2048 an eighth of that.
    const auto automated = [](std::int32_t in, bool old, std::int32_t automation) {
        const auto module = make({{unit, in}, {old_range, old ? 1 : 0}});
        const std::array event{Event{
            .type = EventType::controller, .controller = frequency, .automation = automation}};
        static_cast<void>(run(*module, 1, event));
        return module->controller(frequency);
    };
    CHECK(automated(0, false, 0x8000) == 256);
    CHECK(automated(0, false, 0) == 1);
    CHECK(automated(1, false, 0x8000) == 4000);
    CHECK(automated(2, false, 0x4000) == 8192);
    CHECK(automated(7, false, 0) == 0);
    CHECK(automated(8, false, 0x8000) == 25600);
    CHECK(automated(0, true, 0x8000) == 2048);
    CHECK(automated(2, true, 0x8000) == 2048);
    CHECK(automated(7, true, 0) == 1);
}

TEST_CASE("the importer tells old LFOs from new ones") {
    const auto range = [](int base_version) {
        tests::SunvoxBuilder b;
        b.chunk("SVOX").values("VERS", {0x02010400});
        if (base_version != 0) {
            b.values("BVER", {base_version});
        }
        b.values("SFFF", {0x43}).chunk("SEND");
        b.values("SFFF", {0x51}).text("STYP", "LFO");
        for (const int value : {256, 0, 256, 900, 0, 0}) {
            b.values("CVAL", {value});
        }
        b.chunk("SEND");
        const auto song = formats::import_sunvox(b.file());
        REQUIRE(song.value);
        const auto& module = *song.value->modules.at(1);
        const auto shown = editor::module_type_of(module);
        REQUIRE(shown);
        const auto& info = shown->controllers[frequency];
        CHECK(editor::controller_value(module, info) == 900);
        return std::pair{info.min, info.max};
    };
    CHECK(range(0x01090201) == std::pair{1, 2048});
    CHECK(range(0x01090202) == std::pair{1, 256});
    CHECK(range(0) == std::pair{1, 256}); // The version that wrote the file counts then.
}

TEST_CASE("the interface shows the LFO's range") {
    const auto* const known = editor::find_module_type("LFO");
    REQUIRE(known);
    auto module = editor::make_module(*known);
    const auto set = [&](std::size_t index, std::int32_t value) {
        const auto shown = editor::module_type_of(module);
        REQUIRE(shown);
        editor::set_controller(module, *shown, shown->controllers[index], value);
    };
    const auto info = [&] { return editor::module_type_of(module)->list->infos[frequency]; };
    CHECK(info().min == 1);
    CHECK(info().max == 256);
    set(unit, 7);
    set(frequency, 0);
    CHECK(info().min == 0);
    CHECK(editor::controller_value(module, info()) == 0);
    set(unit, 0);
    CHECK(info().min == 1);
    CHECK(editor::controller_value(module, info()) == 0); // It stays, and counts as 1.
    set(old_range, 1);
    CHECK(info().max == 2048);
    CHECK(editor::pattern_value(info(), 2048) == 0x8000);

    // Inside a MetaModule.
    const auto song = tests::make_song({tests::make_output({1}), module});
    const auto outer = tests::make_metamodule(song, {}, {}, {{1, 4}});
    const auto shown = editor::module_type_of(outer);
    REQUIRE(shown);
    CHECK(shown->controllers[core::metamodule::fixed_controllers].max == 2048);
}
