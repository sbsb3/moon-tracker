// The MetaModule, which plays a song inside a module: mostly by comparing it with the same modules
// outside.

#include "engine/engine.h"
#include "engine/module_factory.h"
#include "formats/project_file.h"
#include "tests/instrument_data.h"
#include "tests/metamodule_data.h"
#include "tests/playback_songs.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <ostream> // doctest prints strings with it.
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace tracker;
using namespace tracker::tests;
using engine::Engine;

namespace {

constexpr std::uint32_t line_frames = 5292; ///< At 125 BPM and 6 ticks per line.

struct Sound {
    std::vector<float> left;
    std::vector<float> right;

    bool operator==(const Sound&) const = default;
};

Sound render(Engine& engine, std::size_t frames) {
    Sound sound{std::vector<float>(frames), std::vector<float>(frames)};
    engine.render(sound.left, sound.right);
    return sound;
}

Sound play(core::Project song, std::size_t lines) {
    Engine engine(std::make_shared<const core::Project>(std::move(song)), {});
    engine.start();
    return render(engine, lines * line_frames);
}

float loudest(const std::vector<float>& samples, std::size_t first_line, std::size_t end_line) {
    float result = 0.0F;
    for (std::size_t i = first_line * line_frames; i < end_line * line_frames; ++i) {
        result = std::max(result, std::fabs(samples[i]));
    }
    return result;
}

bool sounds(const Sound& sound, std::size_t line) {
    return loudest(sound.left, line, line + 1) > 0.01F;
}

/// Leaves the levels alone, so that songs can be compared exactly.
core::Project plain_song(std::vector<core::Module> modules) {
    auto song = make_song(std::move(modules));
    song.global_volume = 256;
    return song;
}

core::Module lead() { return make_generator({128, 0, 100, 0, 0, 8, 0, 1, 0}); }

/// Notes, slides and controller changes for module 1.
core::Pattern phrase() {
    auto pattern = make_pattern(2, 16);
    cell(pattern, 0, 0) = note(61, 1);
    cell(pattern, 1, 1) = note(65, 1, 60);
    cell(pattern, 0, 3) = effect(0x01, 0x20);
    cell(pattern, 1, 4).velocity = 100;
    cell(pattern, 0, 6) = note(128, 1);
    cell(pattern, 0, 8) = note(50, 1);
    cell(pattern, 0, 8).effect = 0x47;
    cell(pattern, 1, 10) = note(128, 1);
    cell(pattern, 0, 12) = note(128, 1);
    return pattern;
}

/// Holds a note of module 1 for some lines.
core::Pattern held(std::uint32_t lines, std::uint32_t total, int key = 61, int velocity = 0) {
    auto pattern = make_pattern(1, total);
    cell(pattern, 0, 0) = note(key, 1, velocity);
    cell(pattern, 0, lines) = note(128, 1);
    return pattern;
}

/// A song inside: short notes of module 1 at the given lines.
core::Project inner_notes(std::uint32_t lines, std::initializer_list<std::uint32_t> at) {
    auto song = plain_song({make_output({1}), lead()});
    auto pattern = make_pattern(1, lines);
    for (const auto line : at) {
        cell(pattern, 0, line) = note(61, 1);
        if (line + 1 < lines) {
            cell(pattern, 0, line + 1) = note(128, 1);
        }
    }
    place(song, std::move(pattern), 0);
    return song;
}

/// The lines of the outer song that sound while a note is held for `lines`.
std::string sounding(core::Module module, std::uint32_t lines, std::uint32_t total) {
    auto song = plain_song({make_output({1}), std::move(module)});
    place(song, held(lines, total), 0);
    const auto sound = play(std::move(song), total);
    std::string result;
    for (std::size_t line = 0; line < total; ++line) {
        result += sounds(sound, line) ? 'x' : '.';
    }
    return result;
}

std::vector<std::string> issues_of(const core::Project& song) {
    return Engine(std::make_shared<const core::Project>(song), {}).issues();
}

} // namespace

TEST_CASE("the input module of a MetaModule plays notes as if it was outside") {
    auto tuned = lead();
    tuned.relative_note = 3;
    tuned.finetune = 20;
    auto outside = plain_song({make_output({1}), tuned});
    place(outside, phrase(), 0);

    // The tunings add up.
    tuned.relative_note = -4;
    auto module = make_metamodule(plain_song({make_output({1}), tuned}), {256, 1, 0, 125, 6});
    module.relative_note = 7;
    auto inside = plain_song({make_output({1}), module});
    place(inside, phrase(), 0);

    const auto expected = play(outside, 20);
    CHECK(loudest(expected.left, 0, 1) > 0.1F);
    const bool same = play(inside, 20) == expected;
    CHECK(same);
    inside.modules[1]->controllers[1] = 2; // No such module.
    CHECK(loudest(play(inside, 4).left, 0, 4) == 0.0F);
}

TEST_CASE("the input module of a MetaModule gets its sound") {
    const auto song = [](core::Module effect) {
        effect.inputs = {2};
        auto result = plain_song({make_output({1}), std::move(effect), lead()});
        auto pattern = phrase();
        for (auto& event : pattern.events) {
            event.module = event.module == 0 ? 0 : 3;
        }
        place(result, std::move(pattern), 0);
        return result;
    };
    const auto echo = make_effect("Echo", {256, 128, 128, 40, 1}, {});
    const auto inside = make_metamodule(plain_song({make_output({1}), echo}), {256, 1, 0, 125, 6});
    const bool same = play(song(inside), 20) == play(song(echo), 20);
    CHECK(same);

    auto bypassed = song(inside);
    bypassed.modules[1]->flags |= core::Module::flag_bypass;
    auto direct = song(echo);
    direct.modules[1]->flags |= core::Module::flag_bypass;
    const bool passes = play(bypassed, 20) == play(direct, 20);
    CHECK(passes);
}

TEST_CASE("a MetaModule plays its song while notes are held") {
    const auto song = inner_notes(4, {0, 2});
    const auto module = [&](int mode) { return make_metamodule(song, {256, 2, mode, 125, 6}); };
    CHECK(sounding(module(0), 6, 12) == "............");
    CHECK(sounding(module(1), 6, 12) == "x.x.x.......");
    CHECK(sounding(module(2), 6, 12) == "x.x.........");
    CHECK(sounding(module(3), 6, 12) == "x.x.x.x.x.x.");
    CHECK(sounding(module(4), 1, 12) == "x.x.........");
    CHECK(sounding(module(1), 1, 12) == "x...........");
}

TEST_CASE("a MetaModule leaves its loop after the last note") {
    // Lines 0 to 3 repeat, and the pattern RL starts at line 6.
    auto song = inner_notes(12, {0, 4, 8});
    auto jump = make_pattern(1, 4);
    cell(jump, 0, 3) = effect(0x31, 0);
    place(song, std::move(jump), 0);
    const auto module = [&](std::initializer_list<InnerOption> options) {
        return make_metamodule(song, {256, 2, 4, 125, 6}, options);
    };
    CHECK(sounding(module({}), 5, 16) == "x...x...x...x...");
    CHECK(sounding(module({InnerOption::ignore_jumps}), 5, 16) == "x...x...x...x...");
    // Without the jump, line 4 of the song follows at line 8, and line 8 at line 12.
    song.patterns[0].content = inner_notes(12, {0, 5, 8}).patterns[0].content;
    CHECK(sounding(module({}), 5, 16) == "x...x...x...x...");
    CHECK(sounding(module({InnerOption::ignore_jumps}), 5, 16) == "x...x....x..x...");

    // The builder of test files doesn't write names of patterns, so this one is in our format.
    auto release = make_pattern(1, 4);
    release.name = "RL";
    cell(release, 0, 1) = note(61, 1);
    cell(release, 0, 2) = note(128, 1);
    place(song, std::move(release), 20);
    auto with_release = module({InnerOption::jump_to_release});
    with_release.data[0].bytes = formats::write_project(song).bytes;
    // The note ends together with a line inside, so the jump comes at once.
    CHECK(sounding(with_release, 5, 16) == "x...x.x.........");
}

// What follows was measured with SunVox 2.1.4d; see docs/metamodule.md.

TEST_CASE("every note starts a MetaModule's song again") {
    const auto song = inner_notes(8, {0});
    const auto lines = [&](int mode, const core::Pattern& pattern) {
        auto outer =
            plain_song({make_output({1}), make_metamodule(song, {256, 2, mode, 125, 6}, {}, {})});
        place(outer, pattern, 0);
        const auto sound = play(std::move(outer), 16);
        std::string result;
        for (std::size_t line = 0; line < 16; ++line) {
            result += sounds(sound, line) ? 'x' : '.';
        }
        return result;
    };
    auto pattern = make_pattern(2, 16);
    cell(pattern, 0, 0) = note(61, 1);
    cell(pattern, 1, 3) = note(61, 1);
    cell(pattern, 0, 5) = note(128, 1);
    CHECK(lines(1, pattern) == "x..x.......x....");
    CHECK(lines(2, pattern) == "x..x............");

    // Without held notes, the song only goes on in the endless modes.
    cell(pattern, 1, 6) = note(128, 1);
    CHECK(lines(3, pattern) == "x..x.......x....");
    cell(pattern, 0, 9) = control(3, 1, 1);
    CHECK(lines(3, pattern) == "x..x............");
    cell(pattern, 0, 9) = control(3, 4, 1);
    CHECK(lines(3, pattern) == "x..x............");
    cell(pattern, 0, 9) = note(core::NoteEvent::all_notes_off, 0);
    CHECK(lines(3, pattern) == "x..x............");
}

TEST_CASE("effects 07 and 09 move a MetaModule's song to a line") {
    auto song = inner_notes(8, {0, 3, 7});
    const auto lines = [&](int mode,
                           std::initializer_list<std::pair<std::uint32_t, core::NoteEvent>> cells) {
        auto outer = plain_song({make_output({1}), make_metamodule(song, {256, 2, mode, 125, 6})});
        auto pattern = make_pattern(1, 16);
        for (const auto& [line, event] : cells) {
            cell(pattern, 0, line) = event;
        }
        place(outer, std::move(pattern), 0);
        const auto sound = play(std::move(outer), 16);
        std::string result;
        for (std::size_t line = 0; line < 16; ++line) {
            result += sounds(sound, line) ? 'x' : '.';
        }
        return result;
    };
    const auto start = [](int number, int value) {
        auto event = note(61, 1);
        event.effect = static_cast<std::uint8_t>(number);
        event.value = static_cast<std::uint16_t>(value);
        return event;
    };
    CHECK(lines(2, {{0, start(9, 2)}}) == ".x...x..........");
    CHECK(lines(1, {{0, start(9, 2)}}) == ".x...xx..x...xx.");
    CHECK(lines(2, {{0, start(7, 0x2000)}}) == ".x...x.........."); // A quarter of the song.
    CHECK(lines(2, {{0, start(7, 0x2FFF)}}) == ".x...x..........");
    CHECK(lines(2, {{0, start(7, 0x8000)}}) == "x..x...x........");
    // Later, on the track of the note.
    CHECK(lines(2, {{0, note(61, 1)}, {2, effect(9, 0)}}) == "x.x..x...x......");
    CHECK(lines(2, {{0, start(9, 7)}, {4, effect(9, 7)}}) == "x...x...........");
    // Beyond the end, a song that repeats begins at its restart line, and others end.
    CHECK(lines(1, {{0, start(9, 8)}}) == "x..x...xx..x...x");
    CHECK(lines(2, {{0, start(9, 8)}}) == "................");
    CHECK(lines(2, {{0, start(9, 0xFFFF)}, {4, effect(9, 7)}}) == "....x...........");
    // With a module, no note is needed.
    auto alone = effect(9, 2);
    alone.module = start(9, 2).module;
    CHECK(lines(2, {{0, alone}}) == ".x...x..........");
    CHECK(lines(2, {{0, effect(9, 2)}}) == "................");
    CHECK(lines(2, {{0, note(61, 1)}, {1, note(128, 1)}, {4, alone}}) == "x....x...x......");
    CHECK(lines(0, {{0, start(9, 2)}}) == "................");

    song.restart_line = 3;
    auto outer = plain_song({make_output({1}), make_metamodule(song, {256, 2, 1, 125, 6})});
    outer.modules[1]->data[0].bytes = formats::write_project(song).bytes;
    auto pattern = make_pattern(1, 8);
    cell(pattern, 0, 0) = start(9, 8);
    place(outer, std::move(pattern), 0);
    const auto sound = play(std::move(outer), 8);
    CHECK(sounds(sound, 0));
    CHECK(!sounds(sound, 1));
    CHECK(sounds(sound, 4));
    CHECK(sounds(sound, 5)); // The restart line again.
}

TEST_CASE("a MetaModule's song keeps the tempo that it has set") {
    auto song = inner_notes(8, {0, 2, 4, 6});
    auto tempo = make_pattern(1, 1);
    cell(tempo, 0, 0) = effect(0x0F, 3); // Twice as fast.
    place(song, std::move(tempo), 1);
    const auto lines = [&](std::initializer_list<InnerOption> options, const core::Pattern& extra) {
        auto outer =
            plain_song({make_output({1}), make_metamodule(song, {256, 2, 2, 125, 6}, options)});
        place(outer, held(12, 16), 0);
        place(outer, extra, 0);
        // How many notes of the song begin in the first four lines.
        const auto sound = play(std::move(outer), 4);
        int begun = 0;
        bool before = false;
        for (std::size_t tick = 0; tick < 24; ++tick) {
            float level = 0.0F;
            for (std::size_t i = tick * 882 + 200; i < (tick + 1) * 882; ++i) {
                level = std::max(level, std::fabs(sound.left[i]));
            }
            begun += level > 0.05F && !before ? 1 : 0;
            before = level > 0.05F;
        }
        return begun;
    };
    const auto nothing = make_pattern(1, 1);
    CHECK(lines({}, nothing) == 4);
    // Following the tempo outside only means to take its changes.
    CHECK(lines({InnerOption::auto_tempo}, nothing) == 4);
    auto again = make_pattern(1, 4);
    cell(again, 0, 2) = control(0x7A, 1, 1); // Six ticks from here on.
    CHECK(lines({InnerOption::auto_tempo}, again) == 3);

    // The second start has the tempo of the first one.
    auto restarted = plain_song({make_output({1}), make_metamodule(song, {256, 2, 1, 125, 6})});
    auto pattern = held(5, 16);
    cell(pattern, 0, 6) = note(61, 1);
    place(restarted, std::move(pattern), 0);
    const auto sound = play(std::move(restarted), 16);
    CHECK(sounds(sound, 6));
    CHECK(sounds(sound, 7)); // At six ticks per line, line 1 inside would be silent.
}

TEST_CASE("a new tempo counts for the rest of a MetaModule's tick") {
    // Ticks of 0.5 become 1.0: the one that is due after line 1 comes half a tick late.
    const auto song = inner_notes(16, {0, 2, 4, 6, 8});
    auto outer = plain_song({make_output({1}), make_metamodule(song, {256, 2, 2, 250, 6})});
    auto pattern = held(12, 16);
    cell(pattern, 0, 1) = control(4, 125, 1);
    place(outer, std::move(pattern), 0);
    const auto sound = play(outer, 4);
    const auto level = [&](double tick) {
        const auto start = static_cast<std::ptrdiff_t>(tick * 882);
        float result = 0.0F;
        for (auto i = start; i < start + 200; ++i) {
            result = std::max(result, std::fabs(sound.left[static_cast<std::size_t>(i)]));
        }
        return result;
    };
    CHECK(level(6.2) < 0.001F); // Line 2 inside would have begun with line 1 outside.
    CHECK(level(6.6) > 0.1F);
}

TEST_CASE("velocity scales what a MetaModule's patterns send, not its sound") {
    auto song = plain_song({make_output({1, 2}), lead(), lead()});
    song.modules[1]->controllers[2] = 0;   // The left channel has the pattern's notes,
    song.modules[2]->controllers[2] = 256; // and the right one those from outside.
    auto notes = make_pattern(1, 8);
    cell(notes, 0, 0) = note(61, 1);
    cell(notes, 0, 4) = note(61, 1);
    place(song, std::move(notes), 0);
    auto outer = plain_song({make_output({1}), make_metamodule(song, {256, 2, 1, 125, 6},
                                                               {InnerOption::apply_velocity})});
    auto pattern = make_pattern(2, 8);
    cell(pattern, 1, 0) = note(61, 1, 129);
    cell(pattern, 1, 2).velocity = 65;
    place(outer, std::move(pattern), 0);
    const auto sound = play(outer, 8);
    const float full = loudest(sound.left, 1, 2);
    CHECK(full > 0.1F);
    CHECK(loudest(sound.left, 3, 4) == doctest::Approx(full).epsilon(0.01));
    CHECK(loudest(sound.left, 5, 6) == doctest::Approx(full / 2).epsilon(0.01));
    const float outside = loudest(sound.right, 1, 2);
    CHECK(loudest(sound.right, 3, 4) == doctest::Approx(outside / 2).epsilon(0.01));
    CHECK(loudest(sound.right, 5, 6) == doctest::Approx(outside / 2).epsilon(0.01));
}

TEST_CASE("notes from outside share the tracks of a MetaModule's patterns") {
    const auto lines = [](std::uint32_t inner_track, std::uint32_t outer_track, int input) {
        auto song = plain_song({make_output({1, 2}), lead(), lead()});
        auto notes = make_pattern(2, 8);
        cell(notes, inner_track, 2) = note(61, 1);
        cell(notes, inner_track, 4) = note(128, 1);
        place(song, std::move(notes), 0);
        auto outer = plain_song({make_output({1}), make_metamodule(song, {256, input, 2, 125, 6})});
        auto pattern = make_pattern(2, 16);
        cell(pattern, outer_track, 0) = note(68, 1);
        cell(pattern, outer_track, 10) = note(128, 1);
        place(outer, std::move(pattern), 0);
        const auto sound = play(std::move(outer), 12);
        std::string result;
        for (std::size_t line = 0; line < 12; ++line) {
            result += sounds(sound, line) ? 'x' : '.';
        }
        return result;
    };
    CHECK(lines(0, 0, 1) == "xxxx........"); // Replaced in line 2, and that note ends in line 4.
    CHECK(lines(1, 1, 1) == "xxxx........");
    CHECK(lines(1, 0, 1) == "xxxxxxxxxx.."); // It sounds on after the end of the song inside.
    CHECK(lines(0, 0, 2) == "xxxxxxxxxx..");
}

TEST_CASE("a MetaModule jumps to its pattern RL in the middle of a line") {
    auto song = inner_notes(24, {});
    auto release = make_pattern(1, 4);
    release.name = "RL";
    cell(release, 0, 0) = note(61, 1);
    place(song, std::move(release), 20);
    auto module = make_metamodule(song, {256, 2, 4, 125, 31}, {InnerOption::jump_to_release});
    module.data[0].bytes = formats::write_project(song).bytes;
    CHECK(sounding(module, 2, 6).starts_with("..x")); // The line inside would last until line 5.
}

TEST_CASE("a MetaModule's volume, tempo and pitch come from outside") {
    const auto song = inner_notes(4, {0, 2});
    CHECK(sounding(make_metamodule(song, {256, 2, 2, 125, 3}), 12, 13) == "xx...........");
    CHECK(sounding(make_metamodule(song, {256, 2, 2, 125, 12}), 12, 13) == "xx..xx.......");

    const auto one_note = [&](core::Module module, int key, int velocity) {
        auto outer = plain_song({make_output({1}), std::move(module)});
        place(outer, held(12, 16, key, velocity), 0);
        return outer;
    };
    // Twice as fast outside. A module that doesn't follow stays as it is.
    auto fast =
        one_note(make_metamodule(song, {256, 2, 2, 125, 6}, {InnerOption::auto_tempo}), 61, 0);
    fast.ticks_per_line = 3;
    auto sound = play(fast, 4);
    CHECK((sounds(sound, 0) && sounds(sound, 1) && !sounds(sound, 2)));
    fast.modules[1]->data = metamodule_data(song);
    sound = play(fast, 4);
    CHECK((sounds(sound, 0) && !sounds(sound, 1) && sounds(sound, 2)));

    const auto level = [&](std::int32_t volume, int velocity,
                           std::initializer_list<InnerOption> options) {
        return loudest(
            play(one_note(make_metamodule(song, {volume, 2, 1, 125, 6}, options), 61, velocity), 1)
                .left,
            0, 1);
    };
    const float full = level(256, 129, {});
    CHECK(level(128, 129, {}) == doctest::Approx(full / 2));
    CHECK(level(256, 65, {}) == full);
    CHECK(level(256, 65, {InnerOption::apply_velocity}) == doctest::Approx(full / 2));

    // Key 61 is C5, where the song has its own pitch.
    const auto transposed = [&](int key, const core::Project& inner) {
        return play(
            one_note(make_metamodule(inner, {256, 2, 1, 125, 6}, {InnerOption::arpeggiator}), key,
                     0),
            2);
    };
    auto higher = song;
    for (auto& event : std::get<core::Pattern>(higher.patterns[0].content).events) {
        event.note = static_cast<std::uint8_t>(event.note == 61 ? 66 : event.note);
    }
    const bool same = transposed(66, song) == transposed(61, higher);
    CHECK(same);
    const bool different = transposed(61, song) != transposed(61, higher);
    CHECK(different);
}

TEST_CASE("users define controllers of a MetaModule") {
    auto song = plain_song({make_output({1}), lead(), make_effect("Echo", {}, {})});
    song.modules[1]->controllers.resize(1);
    auto deeper = plain_song(
        {make_output({1}), make_metamodule(song, {256, 1, 0, 125, 6, 90}, {}, {{1, 1, "Level"}})});
    const auto module = engine::create_module("MetaModule");
    REQUIRE(module);
    const auto data = metamodule_data(
        deeper, {},
        {{1, 6, ""}, {1, 1, "@3Loudness"}, {0, 1, ""}, {1, 200, "Missing"}, {9, 1, ""}});
    std::vector<modules::DataBlock> blocks;
    for (const auto& block : data) {
        blocks.push_back({block.index, block.bytes});
    }
    std::vector<std::string> issues;
    module->load_data(blocks, issues);
    CHECK(issues.empty());
    const auto infos = module->controllers();
    REQUIRE(infos.size() == 5 + 5 + 6);
    CHECK(infos[5].name == "Level"); // A controller that a user has defined inside.
    CHECK(infos[5].max == 256);
    CHECK(infos[5].initial == 90);
    CHECK(infos[5].sunvox_number == 6);
    CHECK(infos[6].name == "Loudness");
    CHECK(infos[6].max == 1024);
    CHECK(infos[7].name == "User 3");
    CHECK(infos[7].max == modules::automation_max);
    CHECK(infos[8].name == "Missing");
    CHECK(infos[10].sunvox_number == 0x7F);
    CHECK(infos[12].sunvox_number == 0x7D);
    CHECK(infos[12].from_automation(1) == 0); // On, which a file stores as 0.
    CHECK(infos[12].from_automation(0) == 1);

    // Its value replaces the one in the song, and patterns change it.
    const auto level = [&](std::int32_t stored, int automation) {
        auto outer = plain_song(
            {make_output({1}), make_metamodule(song, {256, 1, 0, 125, 6, stored}, {}, {{1, 1}})});
        auto pattern = held(12, 16);
        if (automation >= 0) {
            cell(pattern, 0, 1) = control(6, automation, 1);
        }
        place(outer, std::move(pattern), 0);
        return loudest(play(std::move(outer), 4).left, 2, 4);
    };
    CHECK(level(128, -1) > 0.1F);
    CHECK(level(64, -1) == doctest::Approx(level(128, -1) / 2));
    CHECK(level(128, 0x2000) == doctest::Approx(level(128, -1) / 2));
    CHECK(level(0, -1) == 0.0F);
}

TEST_CASE("events for the output inside leave a MetaModule") {
    auto direct = plain_song({make_output({2}), make_module("MultiSynth", 0x08, {135}, {}),
                              make_generator({128, 0, 100, 0, 0, 8, 0, 1, 0}, {1})});
    place(direct, phrase(), 0);
    const auto inside = [&](std::initializer_list<InnerOption> options) {
        auto song = direct;
        song.modules[1] = make_metamodule(
            plain_song({make_output({1}), make_module("MultiSynth", 0x08, {135}, {})}),
            {256, 1, 0, 125, 6}, options);
        return song;
    };
    const auto expected = play(direct, 20);
    CHECK(loudest(expected.left, 0, 1) > 0.1F);
    const bool same = play(inside({}), 20) == expected;
    CHECK(same);
    CHECK(loudest(play(inside({InnerOption::no_event_output}), 4).left, 0, 4) == 0.0F);

    // Patterns can turn it off. Unlike in SunVox, the notes that have left still end.
    auto switched = inside({});
    switched.patterns.clear();
    auto pattern_off = held(3, 12);
    cell(pattern_off, 0, 2) = control(0x7D, 0, 1);
    cell(pattern_off, 0, 5) = note(61, 1);
    cell(pattern_off, 0, 7) = control(0x7D, 1, 1);
    cell(pattern_off, 0, 8) = note(61, 1);
    place(switched, std::move(pattern_off), 0);
    const auto half = play(switched, 12);
    CHECK(sounds(half, 2));
    CHECK(loudest(half.left, 4, 8) < 0.01F);
    CHECK(sounds(half, 8));

    // Patterns inside can play it too, and their notes end with the song.
    auto song = plain_song({make_output({})});
    auto pattern = make_pattern(1, 8);
    cell(pattern, 0, 2) = note(61, 0);
    cell(pattern, 0, 3) = control(1, 0, 0);
    place(song, std::move(pattern), 0);
    auto outer = inside({});
    outer.modules[1] = make_metamodule(song, {256, 1, 1, 125, 6});
    outer.patterns.clear();
    place(outer, held(5, 8), 0);
    const auto sound = play(outer, 8);
    CHECK_FALSE(sounds(sound, 1));
    CHECK(sounds(sound, 2));
    CHECK(loudest(sound.left, 4, 8) < 0.01F); // The volume went to 0.
    std::get<core::Pattern>(song.patterns[0].content).events[3] = {};
    outer.modules[1] = make_metamodule(song, {256, 1, 1, 125, 6});
    const auto ended = play(outer, 8);
    CHECK(sounds(ended, 4));
    CHECK_FALSE(sounds(ended, 6));
}

TEST_CASE("solo and an edit treat a MetaModule like the synth that it contains") {
    auto song = plain_song(
        {make_output({1, 2}),
         make_metamodule(plain_song({make_output({1}), lead()}), {256, 1, 0, 125, 6}, {}, {{1, 1}}),
         lead()});
    place(song, held(12, 16), 0);
    song.modules[2]->flags |= core::Module::flag_solo;
    CHECK(loudest(play(song, 2).left, 0, 2) == 0.0F);
    song.modules[2]->flags = 0x49;

    // Changing a user's controller keeps the note, and moves its volume.
    Engine engine(std::make_shared<const core::Project>(song), {});
    engine.start();
    static_cast<void>(render(engine, 2 * line_frames));
    song.modules[1]->controllers = {256, 1, 0, 125, 6, 64};
    const auto update = engine.prepare_update(std::make_shared<const core::Project>(song));
    engine.apply(*update);
    const auto quiet = render(engine, 2 * line_frames);
    CHECK(loudest(quiet.left, 1, 2) > 0.05F);
    CHECK(loudest(quiet.left, 1, 2) < 0.6F * loudest(play(song, 1).left, 0, 1) * 2);
}

TEST_CASE("songs can be inside each other, but not too deeply") {
    const auto nested = [](std::size_t count) {
        auto song = plain_song({make_output({1}), lead()});
        for (std::size_t i = 0; i < count; ++i) {
            song = plain_song({make_output({1}), make_metamodule(song, {256, 1, 0, 125, 6})});
        }
        place(song, held(12, 16), 0);
        return song;
    };
    auto outside = plain_song({make_output({1}), lead()});
    place(outside, held(12, 16), 0);
    const auto deepest = nested(core::metamodule::max_songs - 1);
    CHECK(issues_of(deepest).empty());
    const bool same = play(deepest, 3) == play(outside, 3);
    CHECK(same);
    const auto too_deep = nested(core::metamodule::max_songs);
    CHECK(loudest(play(too_deep, 3).left, 0, 3) == 0.0F);
    REQUIRE(issues_of(too_deep).size() == 1);
    CHECK(issues_of(too_deep)[0].ends_with("too many songs are inside each other"));
}

TEST_CASE("problems with the song inside are reported") {
    auto inner = plain_song({make_output({1, 2}), lead(), make_effect("Not yet", {}, {})});
    auto module = make_metamodule(inner, {256, 1, 0, 125, 6});
    module.name = "Lead";
    auto song = plain_song({make_output({1}), module});
    CHECK(issues_of(song) ==
          std::vector<std::string>{
              "MetaModule: module type \"Not yet\" isn't available and stays silent"});
    const auto imported = formats::read_song(write_sunvox(song));
    REQUIRE(imported.value);
    CHECK(std::ranges::any_of(imported.issues, [](const auto& issue) {
        return issue.message.starts_with("in 'Lead") && issue.message.ends_with("'Not yet'");
    }));
    song.modules[1]->data[0].bytes = {std::byte{1}};
    REQUIRE(issues_of(song).size() == 1);
    CHECK(issues_of(song)[0].starts_with("MetaModule: the song inside can't be read"));
}

TEST_CASE("damaged data in a MetaModule is harmless") {
    const auto song = metamodule_song(1);
    std::mt19937 random(1);
    for (int i = 0; i < 150; ++i) {
        auto damaged = song;
        for (auto& module : damaged.modules) {
            for (auto& block : module->data) {
                for (int change = 0; change < 6 && !block.bytes.empty(); ++change) {
                    block.bytes[random() % block.bytes.size()] = static_cast<std::byte>(random());
                }
                if (random() % 8 == 0) {
                    block.bytes.resize(random() % (block.bytes.size() + 1));
                }
            }
        }
        const auto sound = play(damaged, 3);
        CHECK(std::ranges::all_of(sound.left, [](float value) { return std::isfinite(value); }));
    }
}

TEST_CASE("a MetaModule can be the effect inside a Sampler") {
    const auto inner = plain_song({make_output({1}), make_module("Amplifier", 0x51, {256}, {})});
    const auto meta = formats::write_module(make_metamodule(
        inner, {256, 1, 0, 125, 6, 256}, {}, {{.module = 1, .controller = 1, .name = "Volume"}}));
    REQUIRE(meta.error.empty());
    const auto play_with = [](std::vector<std::byte> effect, int controller) {
        auto sampler = make_module("Sampler", 0x49, {256, 128, 1, 1, 2}, {});
        InstrumentData instrument;
        instrument.samples = {{.frames = 3000, .loop = 1, .loop_length = 3000}};
        instrument.fine = {{.flags = 1, .points = {{0, 32768}, {5000, 32768}}}};
        sampler.data = instrument_data(instrument);
        add_effect(sampler.data, std::move(effect),
                   {{.flags = 1, .controller = controller, .points = {{0, 0}, {40, 32768}}}});
        auto song = plain_song({make_output({1}), std::move(sampler)});
        auto pattern = make_pattern(1, 16);
        cell(pattern, 0, 0) = note(60, 1);
        cell(pattern, 0, 4) = note(67, 1);
        cell(pattern, 0, 6) = note(62, 1);
        place(song, std::move(pattern), 0);
        Engine engine(std::make_shared<const core::Project>(std::move(song)), {});
        CHECK(engine.issues().empty());
        engine.start();
        return render(engine, 10 * line_frames);
    };
    // Its first own controller sets the volume of the Amplifier inside.
    const auto through = play_with(meta.bytes, 5);
    const auto direct = play_with(effect_file("Amplifier", {}), 0);
    CHECK(loudest(direct.left, 5, 10) > 0.1F);
    float difference = 0.0F;
    for (std::size_t i = 0; i < direct.left.size(); ++i) {
        difference = std::max(difference, std::fabs(direct.left[i] - through.left[i]));
    }
    CHECK(difference < 1.0e-5F);
}
