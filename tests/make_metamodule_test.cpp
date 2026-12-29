// Turning modules of a song into a MetaModule, mostly by comparing the sound before and after.

#include "core/edit.h"
#include "editor/control_targets.h"
#include "editor/make_metamodule.h"
#include "editor/metamodule.h"
#include "editor/module_types.h"
#include "engine/engine.h"
#include "tests/metamodule_data.h"
#include "tests/song_writer.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <ostream> // doctest prints strings with it.
#include <string>
#include <utility>
#include <vector>

using namespace tracker;
using namespace tracker::tests;

namespace {

std::vector<float> play(const core::Project& song) {
    engine::Engine engine(std::make_shared<const core::Project>(song), {});
    for (const auto& issue : engine.issues()) {
        FAIL_CHECK(issue);
    }
    engine.start();
    std::vector<float> left(5292 * 20);
    std::vector<float> right(left.size());
    engine.render(left, right);
    left.insert(left.end(), right.begin(), right.end());
    return left;
}

/// The largest difference. Several modules are added up in another order inside.
float difference(const std::vector<float>& a, const std::vector<float>& b) {
    REQUIRE(a.size() == b.size());
    float result = 0.0F;
    for (std::size_t i = 0; i < a.size(); ++i) {
        result = std::max(result, std::fabs(a[i] - b[i]));
    }
    return result;
}

float loudest(const std::vector<float>& sound) {
    return difference(sound, std::vector<float>(sound.size()));
}

editor::MadeMetaModule make(core::Project& song, std::initializer_list<std::size_t> slots) {
    return editor::make_metamodule(song, std::vector<std::size_t>(slots));
}

/// Makes a MetaModule, and checks that the song sounds as before.
core::Module check_same(core::Project song, std::initializer_list<std::size_t> slots) {
    const auto before = play(song);
    CHECK(loudest(before) > 0.01F);
    const auto made = make(song, slots);
    CHECK(made.message == "");
    REQUIRE(made.slot);
    CHECK(difference(play(song), before) < 1e-6F);
    for (const auto slot : slots) {
        CHECK((slot == 0 || slot == *made.slot || !song.modules[slot]));
    }
    return *song.modules[*made.slot];
}

std::string refusal(core::Project song, std::initializer_list<std::size_t> slots) {
    const auto before = song;
    const auto made = make(song, slots);
    CHECK_FALSE(made.slot);
    CHECK((song == before));
    return made.message;
}

bool contains(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

core::Module lead(std::vector<std::int32_t> inputs = {}) {
    return make_generator({128, 0, 100, 0, 20, 8, 0, 1, 0}, std::move(inputs));
}

/// Output, tuned lead, Echo and Filter in a row, a Reverb beside them, and notes for the lead.
core::Project chain() {
    auto tuned = lead();
    tuned.relative_note = 5;
    tuned.finetune = -30;
    auto song = make_song({make_output({3, 4}), std::move(tuned),
                           make_effect("Echo", {200, 100, 100, 60, 1}, {1}),
                           make_effect("Filter", {}, {2, 1}), make_effect("Reverb", {}, {3})});
    auto pattern = make_pattern(2, 16);
    tests::cell(pattern, 0, 0) = note(61, 1);
    tests::cell(pattern, 1, 1) = note(65, 1, 60);
    tests::cell(pattern, 0, 3) = effect(0x01, 0x20);
    tests::cell(pattern, 1, 5) = effect(0x0F, 4); // The tempo inside has to follow.
    tests::cell(pattern, 0, 6) = note(128, 1);
    tests::cell(pattern, 0, 8) = note(50, 1);
    tests::cell(pattern, 1, 10) = note(128, 1);
    tests::cell(pattern, 0, 12) = note(128, 1);
    place(song, std::move(pattern), 0);
    return song;
}

} // namespace

TEST_CASE("modules sound the same inside a MetaModule") {
    const auto song = chain();
    CHECK(check_same(song, {1}).inputs.empty());
    CHECK(check_same(song, {2, 1, 2, 0}).inputs.empty()); // The output stays.
    check_same(song, {1, 2, 3});
    check_same(song, {1, 2, 3, 4});

    // Effects alone get sound from outside, also from several modules.
    const auto filter = check_same(song, {3});
    CHECK(filter.inputs == std::vector<std::int32_t>{2, 1});
    const auto reverb = check_same(song, {4});
    CHECK(reverb.inputs == std::vector<std::int32_t>{3});
    CHECK(reverb.controllers[1] == 1);

    // Again, with a MetaModule inside.
    auto twice = song;
    REQUIRE(make(twice, {1, 2}).slot);
    check_same(twice, {1, 3});
}

TEST_CASE("a loop with Feedback modules can go into a MetaModule, or around one") {
    auto song = chain();
    song.modules[2]->inputs.push_back(6);
    song.modules.emplace_back(make_effect("Feedback", {8000, 0}, {3}));
    song.modules.emplace_back(make_effect("Feedback", {5000, 0}, {5}));
    check_same(song, {1, 2, 3, 5, 6});
    check_same(song, {3});
    // The MetaModule around both would have no delay that lets it be part of a loop.
    CHECK(contains(refusal(song, {5, 6}), "between"));
    CHECK(contains(refusal(song, {5}), "pair"));
    CHECK(contains(refusal(song, {2, 6}), "pair"));
}

TEST_CASE("patterns still change the controllers of modules in a MetaModule") {
    auto song = chain();
    auto& pattern = std::get<core::Pattern>(song.patterns[0].content);
    tests::cell(pattern, 1, 2) = control(1, 0x2000, 2); // The Echo's.
    tests::cell(pattern, 1, 4) = control(1, 0x3000, 1);
    tests::cell(pattern, 1, 7) = control(1, 0x7000, 1);
    tests::cell(pattern, 0, 9) = control(1, 0x1000); // Of the module that plays.
    tests::cell(pattern, 0, 2) = control(4, 0x100, 4);
    const auto module = check_same(song, {1, 2, 3});
    const auto users = editor::read_user_controllers(module);
    REQUIRE(users.size() == 2);
    CHECK((users[0] == editor::UserController{"Generator: Volume", 1, 1}));
    CHECK(users[1].module == 2);

    const auto made = make(song, {1, 2, 3});
    REQUIRE(made.slot == 1);
    const auto& after = std::get<core::Pattern>(song.patterns[0].content);
    CHECK(after.event_at(1, 2) == control(7, 0x2000, 1));
    CHECK(after.event_at(0, 9) == control(6, 0x1000));
    CHECK(after.event_at(0, 2) == control(4, 0x100, 4)); // Not one of them.
    CHECK(after.event_at(0, 0) == note(61, 1));
}

TEST_CASE("MIDI controllers still change modules in a MetaModule") {
    auto song = chain();
    song.modules[2]->midi_controls = {{2, 4, 74, 0x7000, 0x10}, {200, 0, 1, 0, 1}};
    song.modules[4]->midi_controls = {{1, 0, 7, 0, 0x8000}}; // Stays outside.
    const core::MidiNotes notes{core::MidiNotes::When::always, 5};
    song.modules[1]->midi_notes = notes;
    const auto made = check_same(song, {1, 2, 3});
    // What the Echo doesn't have is left out.
    const auto users = editor::read_user_controllers(made);
    REQUIRE(users.size() == 1);
    CHECK(users[0].module == 2);
    CHECK(users[0].controller == 2);
    const std::vector<core::MidiControl> expected{{6, 4, 74, 0x7000, 0x10}};
    CHECK((made.midi_controls == expected));
    CHECK((made.midi_notes == notes));
}

TEST_CASE("modules that send notes work inside a MetaModule and outside") {
    // MultiSynth (1) plays two synths, and the second one also through a Glide.
    auto song = make_song(
        {make_output({2, 3}), make_synth("MultiSynth"), lead({1}), lead({4}), make_synth("Glide")});
    song.modules[4]->inputs = {1};
    song.modules[2]->finetune = 60;
    auto pattern = make_pattern(1, 12);
    tests::cell(pattern, 0, 0) = note(61, 1);
    tests::cell(pattern, 0, 5) = note(66, 1);
    tests::cell(pattern, 0, 9) = note(128, 1);
    place(song, std::move(pattern), 0);
    check_same(song, {1, 2, 3, 4});
    check_same(song, {2});    // Gets the notes from outside.
    check_same(song, {4});    // Sends them out again.
    check_same(song, {3, 4}); // Both.
    CHECK(contains(refusal(song, {1}), "treats each of them differently"));
}

TEST_CASE("what can't sound the same isn't made into a MetaModule") {
    const auto song = chain();
    CHECK(contains(refusal(song, {}), "Select"));
    CHECK(contains(refusal(song, {0, 99}), "Select"));
    CHECK(contains(refusal(song, {1, 3}), "02 Echo too: it lies between"));
    CHECK(contains(refusal(song, {1, 4}), "too: it lies between")); // Two of them, one by one.
    auto apart = song;
    apart.modules[3]->inputs = {2};
    apart.modules[4]->inputs = {3, 1};
    CHECK(contains(refusal(apart, {1, 2}), "different modules"));

    auto solo = song;
    solo.modules[4]->flags |= core::Module::flag_solo;
    CHECK(contains(refusal(solo, {1}), "solo"));

    auto two = make_song({make_output({1, 2}), lead(), lead()});
    auto pattern = make_pattern(2, 4);
    tests::cell(pattern, 0, 0) = note(61, 1);
    tests::cell(pattern, 1, 0) = note(61, 2);
    place(two, std::move(pattern), 0);
    CHECK(contains(refusal(two, {1, 2}), "01 Generator and 02 Generator"));

    // The controllers get other numbers, which a MultiCtl outside wouldn't know.
    auto multictl = song;
    multictl.modules.emplace_back(make_synth("MultiCtl"));
    multictl.modules[1]->inputs = {5};
    CHECK(contains(refusal(multictl, {1}), "05 MultiCtl"));

    auto side_chain = song;
    side_chain.modules[3] = make_effect("Compressor", {}, {2, 1});
    CHECK(contains(refusal(side_chain, {3}), "tells its inputs apart"));
    CHECK(contains(refusal(side_chain, {1, 2}), "Select 03"));

    auto moved = song;
    moved.modules.emplace_back(make_effect("Sound2Ctl", {}, {}));
    REQUIRE(core::connect(moved, moved.modules.size() - 1, 1, 1));
    CHECK(contains(refusal(moved, {1}), "moves a controller"));

    auto many = song;
    auto& cells = std::get<core::Pattern>(many.patterns[0].content);
    cells = make_pattern(1, 120);
    for (std::uint32_t line = 0; line < 97; ++line) {
        tests::cell(cells, 0, line) = control(static_cast<int>(line) + 1, 0, 1);
    }
    CHECK(contains(refusal(many, {1}), "97 controllers"));

    auto deep = song;
    for (std::uint32_t songs = 2; songs <= core::metamodule::max_songs; ++songs) {
        REQUIRE(make(deep, {1}).slot);
    }
    CHECK(contains(refusal(deep, {1}), "Too many songs"));
}

TEST_CASE("differences that a MetaModule makes are reported") {
    const auto message = [](core::NoteEvent event, bool supertracks = false) {
        auto song = chain();
        core::set_supertracks(song, supertracks);
        tests::cell(std::get<core::Pattern>(song.patterns[0].content), 0, 0) = event;
        const auto made = make(song, {1, 2});
        CHECK(made.slot);
        return made.message;
    };
    auto panned = note(61, 1);
    panned.controller = 3;
    CHECK(contains(message(panned), "single notes"));
    auto muted = effect(0x13, 1);
    muted.module = 3;
    CHECK(contains(message(muted), "mute"));
    CHECK(contains(message(control(1, 5), true), "module number"));
    CHECK(message(control(1, 5)) == "");
}
