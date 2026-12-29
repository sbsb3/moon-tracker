// Merging songs, mostly by comparing the sound with that of the two apart.

#include "core/edit.h"
#include "editor/merge.h"
#include "engine/engine.h"
#include "tests/project_example.h"
#include "tests/song_writer.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <ostream> // doctest prints strings with it.
#include <variant>
#include <vector>

using namespace tracker;
using namespace tracker::tests;

namespace {

constexpr std::size_t frames_per_line = 5292; // With 125 BPM, 6 ticks per line and 44100 Hz.

std::vector<float> play(const core::Project& song) {
    engine::Engine engine(std::make_shared<const core::Project>(song), {});
    engine.start();
    std::vector<float> left(frames_per_line * 24);
    std::vector<float> right(left.size());
    engine.render(left, right);
    return left;
}

core::Module lead(std::vector<std::int32_t> inputs = {}) {
    return make_generator({128, 0, 128, 0, 20, 8, 0, 1, 0}, std::move(inputs));
}

core::Project open_song() {
    auto song = make_song({make_output({1}), lead()});
    auto pattern = make_pattern(2, 16);
    tests::cell(pattern, 0, 0) = note(50, 1);
    tests::cell(pattern, 1, 5) = note(57, 1);
    place(song, pattern, 0);
    return song;
}

/// Its modules have the same numbers, with a gap, and one event leads nowhere.
core::Project other_song() {
    auto song = make_song({make_output({3}), lead()});
    song.modules.emplace_back();
    song.modules.emplace_back(make_effect("Amplifier", {128, 128, 128, 0, 128, 0}, {1}));
    auto pattern = make_pattern(2, 8);
    tests::cell(pattern, 0, 0) = note(62, 1);
    tests::cell(pattern, 0, 4) = control(1, 0x3000, 3);
    tests::cell(pattern, 1, 2) = note(70, 9);
    tests::cell(pattern, 1, 3) = note(70, 2);
    place(song, pattern, 0);
    place_clone(song, 0, 8);
    song.patterns.back().y = 32;
    return song;
}

} // namespace

TEST_CASE("merged songs play like the two apart") {
    const auto ours = open_song();
    const auto theirs = other_song();
    const auto first = play(ours);
    const auto second = play(theirs);
    for (const std::int32_t line : {0, 6}) {
        CAPTURE(line);
        auto song = ours;
        const auto merged = editor::merge_project(song, theirs, line);
        REQUIRE(merged.done);
        CHECK(merged.notes.empty());
        const auto both = play(song);
        const auto delay = static_cast<std::size_t>(line) * frames_per_line;
        float difference = 0.0F;
        float loudest = 0.0F;
        for (std::size_t i = 0; i < both.size(); ++i) {
            const float later = i < delay ? 0.0F : second[i - delay];
            loudest = std::max(loudest, std::fabs(later));
            const float error = std::fabs(both[i] - first[i] - later);
            difference = std::max(difference, error);
        }
        CHECK(loudest > 0.01F);
        CHECK(difference < 1e-6F);
    }
}

TEST_CASE("merged modules and patterns get new numbers and places") {
    auto song = open_song();
    const auto before = song;
    const auto merged = editor::merge_project(song, other_song(), 6);
    REQUIRE(merged.done);
    CHECK(merged.modules == std::vector<std::size_t>{2, 3});
    CHECK(merged.patterns == std::vector<std::size_t>{1, 2});
    CHECK((song.modules[1] == before.modules[1]));
    CHECK((song.patterns[0] == before.patterns[0]));
    CHECK(core::connected(song, 3, 0));
    CHECK(core::connected(song, 2, 3));
    CHECK_FALSE(core::connected(song, 2, 0));
    CHECK(song.modules[2]->y > song.modules[1]->y);

    const auto& pattern = *song.pattern_for_slot(1);
    CHECK(pattern.event_at(0, 0).module == 3);
    CHECK(pattern.event_at(0, 4).module == 4);
    // Modules that don't exist stay so, also when others are added.
    const std::size_t nowhere = pattern.event_at(1, 2).module - std::size_t{1};
    CHECK(pattern.event_at(1, 3).module == nowhere + 1);
    CHECK_FALSE(song.has_module(static_cast<std::int64_t>(nowhere)));
    CHECK(core::add_module(song, lead()) != nowhere);

    CHECK(std::get<core::PatternClone>(song.patterns[2].content).source == 1);
    CHECK(song.patterns[1].x == 6);
    CHECK(song.patterns[1].y == 32); // Below the open song's.
    CHECK(song.patterns[2].x == 14);
    CHECK(song.patterns[2].y == 64);
}

TEST_CASE("merging names what may sound different") {
    const auto theirs = other_song();
    const auto notes = [&](auto change) {
        auto song = open_song();
        auto other = theirs;
        change(song, other);
        const auto merged = editor::merge_project(song, other, 0);
        CHECK(merged.done);
        return merged.notes.size();
    };
    using core::Project;
    CHECK(notes([](Project&, Project&) {}) == 0);
    CHECK(notes([](Project&, Project& other) { other.bpm = 90; }) == 1);
    CHECK(notes([](Project& song, Project&) { song.global_volume = 90; }) == 1);
    CHECK(notes([](Project& song, Project&) { core::set_supertracks(song, true); }) == 1);
    CHECK(notes([](Project&, Project& other) {
              other.modules[1]->flags |= core::Module::flag_solo;
          }) == 1);
    CHECK(notes([](Project& song, Project&) {
              song.patterns[0].flags |= core::PatternSlot::flag_solo;
          }) == 1);
    CHECK(notes([](Project& song, Project&) {
              tests::cell(std::get<core::Pattern>(song.patterns[0].content), 1, 1) =
                  effect(0x31, 2);
          }) == 1);
    CHECK(notes([](Project& song, Project&) { // Only the time grid.
              tests::cell(std::get<core::Pattern>(song.patterns[0].content), 1, 1) =
                  effect(0x0F, 0xF003);
          }) == 0);
    CHECK(notes([](Project& song, Project& other) { // Nothing of it plays.
              other.patterns.clear();
              song.bpm = 90;
          }) == 0);
}

TEST_CASE("merged patterns stay on the supertrack that they shared") {
    auto song = open_song();
    auto other = other_song();
    core::set_supertracks(song, true);
    core::set_supertracks(other, true);
    other.patterns[0].y = -70; // All rows above the first belong to it.
    other.patterns[1].y = 0;
    const auto first = editor::merge_project(song, other, 0);
    REQUIRE(first.done);
    CHECK(song.patterns[1].supertrack() == 1);
    CHECK(song.patterns[2].supertrack() == 1);
    CHECK(first.notes.empty());

    song.patterns[0].y = 63 * 32; // Nothing is left below.
    CHECK(editor::merge_project(song, other, 0).notes.size() == 1);
}

TEST_CASE("songs merge with empty ones and with themselves") {
    auto song = open_song();
    const auto before = song;
    const auto nothing = editor::merge_project(song, {}, 0);
    CHECK(nothing.done);
    CHECK((song == before));

    core::Project empty = make_song({make_output({})});
    REQUIRE(editor::merge_project(empty, before, 0).done);
    CHECK((empty.patterns == before.patterns));
    CHECK(core::connected(empty, 1, 0));

    // One with a damaged pattern, empty slots and unknown modules.
    const auto example = project_v1();
    auto twice = example;
    const auto merged = editor::merge_project(twice, example, 3);
    REQUIRE(merged.done);
    REQUIRE(merged.patterns.size() == 3);
    CHECK((twice.patterns[merged.patterns[1]].foreign == example.patterns[2].foreign));
}

TEST_CASE("a merge without enough room changes nothing") {
    auto song = open_song();
    song.patterns.resize(core::EditLimits::slots - 1, song.patterns[0]);
    const auto size = song.modules.size();
    CHECK_FALSE(editor::merge_project(song, other_song(), 0).done);
    CHECK(song.modules.size() == size);
}
