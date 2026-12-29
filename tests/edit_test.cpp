#include "core/edit.h"
#include "core/links.h"
#include "tests/song_writer.h"

#include <doctest/doctest.h>

#include <cstdint>
#include <limits>
#include <ostream> // doctest prints strings with it.
#include <variant>
#include <vector>

using namespace tracker;
using core::Block;
using core::Module;
using tests::make_effect;
using tests::make_generator;
using tests::make_output;

namespace {

core::NoteEvent note(int number) { return tests::note(number, 1); }

core::Pattern column(const std::vector<int>& notes) {
    auto pattern = core::make_pattern(1, static_cast<std::uint32_t>(notes.size()));
    for (std::uint32_t i = 0; i < notes.size(); ++i) {
        core::cell(pattern, 0, i)->note = static_cast<std::uint8_t>(notes[i]);
    }
    return pattern;
}

std::vector<int> notes(const core::Pattern& pattern, std::uint32_t track = 0) {
    std::vector<int> result;
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        result.push_back(pattern.event_at(track, line).note);
    }
    return result;
}

} // namespace

TEST_CASE("lines are inserted and deleted on some tracks only") {
    auto pattern = core::make_pattern(2, 4);
    for (std::uint32_t line = 0; line < 4; ++line) {
        *core::cell(pattern, 0, line) = *core::cell(pattern, 1, line) =
            note(static_cast<int>(line) + 1);
    }
    SUBCASE("insert") {
        core::insert_line(pattern, 1, 0, 1);
        CHECK(notes(pattern, 0) == std::vector{1, 0, 2, 3});
    }
    SUBCASE("insert at the end") {
        core::insert_line(pattern, 3, 0, 1);
        CHECK(notes(pattern, 0) == std::vector{1, 2, 3, 0});
    }
    SUBCASE("delete") {
        core::delete_line(pattern, 1, 0, 1);
        CHECK(notes(pattern, 0) == std::vector{1, 3, 4, 0});
    }
    SUBCASE("outside") {
        core::insert_line(pattern, 4, 0, 1);
        core::delete_line(pattern, 9, 0, 1);
        CHECK(notes(pattern, 0) == std::vector{1, 2, 3, 4});
    }
    CHECK(notes(pattern, 1) == std::vector{1, 2, 3, 4});
}

TEST_CASE("resizing keeps the events that still fit") {
    auto pattern = core::make_pattern(2, 2);
    *core::cell(pattern, 1, 1) = note(5);
    REQUIRE(core::resize_pattern(pattern, 3, 4));
    CHECK(pattern.events.size() == 12);
    CHECK(pattern.event_at(1, 1) == note(5));
    REQUIRE(core::resize_pattern(pattern, 1, 4));
    CHECK(notes(pattern) == std::vector{0, 0, 0, 0});
    CHECK_FALSE(core::resize_pattern(pattern, 0, 4));
    CHECK_FALSE(core::resize_pattern(pattern, 1, core::EditLimits::lines + 1));
}

TEST_CASE("patterns can be long or wide, but not both") {
    using Limits = core::EditLimits;
    auto pattern = core::make_pattern(1, 4);
    CHECK(core::resize_pattern(pattern, 4, Limits::lines));
    CHECK_FALSE(core::resize_pattern(pattern, 5, Limits::lines));
    CHECK(core::resize_pattern(pattern, Limits::tracks, 1024));
    CHECK_FALSE(core::resize_pattern(pattern, Limits::tracks, 1025));
    CHECK_FALSE(core::resize_pattern(pattern, 65537, 65536)); // 65536 in 32 bits.
    CHECK(pattern.lines == 1024);
    pattern = core::make_pattern(Limits::tracks, Limits::lines);
    CHECK(pattern.tracks == Limits::tracks);
    CHECK(pattern.lines == 1024);
    // One from a file can be larger, and then shrink or stay.
    pattern.lines = 5000;
    CHECK(core::resize_pattern(pattern, Limits::tracks, 4000));
    CHECK_FALSE(core::resize_pattern(pattern, Limits::tracks, 4001));
}

TEST_CASE("the nearest row of the timeline is the supertrack") {
    constexpr auto far = std::numeric_limits<std::int32_t>::max();
    struct Case {
        std::int32_t y;
        std::int32_t row;
        std::int32_t supertrack;
    };
    core::PatternSlot slot;
    for (const auto& [y, row, supertrack] :
         {Case{0, 0, 0}, Case{15, 0, 0}, Case{16, 1, 1}, Case{47, 1, 1}, Case{48, 2, 2},
          Case{-16, 0, 0}, Case{-17, -1, 0}, Case{-49, -2, 0}, Case{63 * 32, 63, 63},
          Case{64 * 32, 64, 63}, Case{far, 1 << 26, 63}, Case{-far - 1, -(1 << 26), 0}}) {
        slot.y = y;
        CAPTURE(y);
        CHECK(slot.row() == row);
        CHECK(slot.supertrack() == supertrack);
    }
}

TEST_CASE("blocks are cut at the pattern's edges") {
    auto pattern = column({1, 2, 3, 4});
    const auto clip = core::copy_block(pattern, {0, 2, 5, 0xFFFFFFFF});
    CHECK(clip.tracks == 1);
    CHECK(clip.lines == 2);
    core::paste(pattern, 0, 3, clip);
    CHECK(notes(pattern) == std::vector{1, 2, 3, 3});
    core::paste(pattern, 7, 9, clip);
    core::clear_block(pattern, {0, 1, 1, 2});
    CHECK(notes(pattern) == std::vector{1, 0, 0, 3});
}

TEST_CASE("a damaged pattern can be edited") {
    auto pattern = column({1, 2, 3, 4});
    pattern.events.erase(pattern.events.begin() + 1, pattern.events.end()); // As if damaged.
    CHECK(core::copy_block(pattern, {0, 0, 1, 4}).events.size() == 4);
    REQUIRE(core::cell(pattern, 0, 3) != nullptr);
    CHECK(pattern.events.size() == 4);
    CHECK(core::cell(pattern, 1, 0) == nullptr);
}

TEST_CASE("notes are transposed all or not at all") {
    auto pattern = column({1, 60, core::NoteEvent::note_off, 0});
    CHECK_FALSE(core::transpose_block(pattern, {0, 0, 1, 4}, -1));
    CHECK(notes(pattern) == std::vector{1, 60, 128, 0});
    CHECK(core::transpose_block(pattern, {0, 0, 1, 4}, 12));
    CHECK(notes(pattern) == std::vector{13, 72, 128, 0});
    CHECK_FALSE(core::transpose_block(pattern, {0, 0, 1, 4}, 49));
    CHECK_FALSE(core::transpose_block(pattern, {0, 0, 1, 4}, 0x7FFFFFFF));
    CHECK_FALSE(core::transpose_block(pattern, {0, 2, 1, 2}, 1));
}

TEST_CASE("values are interpolated between two events") {
    auto pattern = core::make_pattern(2, 5);
    *core::cell(pattern, 0, 0) = tests::control(3, 0x8000, 1);
    *core::cell(pattern, 0, 4) = tests::control(3, 0, 1);
    *core::cell(pattern, 1, 0) = tests::control(3, 0, 1);
    *core::cell(pattern, 1, 4) = tests::control(4, 0, 1); // Another controller.
    REQUIRE(core::interpolate(pattern, {0, 0, 2, 5}, core::Columns(core::Field::value)));
    CHECK(pattern.event_at(0, 1) == tests::control(3, 0x6000, 1));
    CHECK(pattern.event_at(0, 3) == tests::control(3, 0x2000, 1));
    CHECK(pattern.event_at(1, 2) == core::NoteEvent{});
    CHECK_FALSE(core::interpolate(pattern, {1, 0, 1, 5}, core::Columns(core::Field::value)));
    CHECK_FALSE(core::interpolate(pattern, {0, 0, 1, 2}, core::Columns(core::Field::value)));
}

TEST_CASE("clones share a pattern until they are detached") {
    core::Project song;
    REQUIRE(core::add_pattern(song, column({1, 2}), 0, 0) == 0);
    REQUIRE(core::clone_pattern(song, 0, 2, 0) == 1);
    REQUIRE(core::clone_pattern(song, 1, 4, 0) == 2); // Of a clone: refers to the original.
    CHECK(std::get<core::PatternClone>(song.patterns[2].content).source == 0);
    CHECK(core::song_end(song) == 6);
    core::cell(*core::pattern_for_slot(song, 1), 0, 0)->note = 9;
    CHECK(notes(*song.pattern_for_slot(2)) == std::vector{9, 2});

    SUBCASE("detach") {
        REQUIRE(core::detach_clone(song, 1));
        CHECK_FALSE(core::detach_clone(song, 1));
        core::cell(*core::pattern_for_slot(song, 1), 0, 0)->note = 7;
        CHECK(notes(*song.pattern_for_slot(0)) == std::vector{9, 2});
    }
    SUBCASE("remove the original") {
        REQUIRE(core::remove_pattern(song, 0));
        CHECK(song.pattern_for_slot(0) == nullptr);
        CHECK(std::holds_alternative<core::Pattern>(song.patterns[1].content));
        CHECK(std::get<core::PatternClone>(song.patterns[2].content).source == 1);
        CHECK(notes(*song.pattern_for_slot(2)) == std::vector{9, 2});
        CHECK(song.patterns[1].x == 2);
        CHECK_FALSE(core::remove_pattern(song, 0));
        CHECK(core::add_pattern(song, column({1}), 0, 0) == 0); // The slot is free again.
    }
    CHECK_FALSE(core::clone_pattern(song, 99, 0, 0));
    CHECK_FALSE(core::remove_pattern(song, 99));
}

TEST_CASE("modules are connected without loops") {
    core::Project song;
    song.modules = {make_output({}), make_generator(), make_effect("Echo", {}, {}),
                    make_effect("Delay", {}, {})};
    CHECK(core::connect(song, 1, 2));
    CHECK_FALSE(core::connect(song, 1, 2)); // Exists.
    CHECK(core::connect(song, 2, 3));
    CHECK(core::connect(song, 3, 0));
    CHECK_FALSE(core::connect(song, 3, 2));
    CHECK_FALSE(core::connect(song, 3, 1));
    CHECK_FALSE(core::connect(song, 2, 2));
    CHECK_FALSE(core::connect(song, 0, 1)); // The output has none.
    CHECK_FALSE(core::connect(song, 9, 1));
    CHECK_FALSE(core::connect(song, 1, 9));
    CHECK(core::disconnect(song, 2, 3));
    CHECK_FALSE(core::disconnect(song, 2, 3));
    CHECK(song.modules[3]->inputs == std::vector{Module::no_link});
    CHECK(core::connect(song, 1, 3)); // Uses the free place.
    CHECK(song.modules[3]->inputs == std::vector{1});
}

TEST_CASE("two Feedback modules allow a loop") {
    core::Project song;
    song.modules = {make_output({}), make_effect("Echo", {}, {}), make_effect("Feedback", {}, {}),
                    make_effect("Feedback", {}, {})};
    CHECK(core::connect(song, 1, 2));
    CHECK_FALSE(core::connect(song, 2, 1));
    CHECK(core::connect(song, 3, 1));
    CHECK(core::connect(song, 2, 3));
    CHECK_FALSE(core::connect(song, 3, 2)); // Neither would be heard.
    CHECK_FALSE(core::connect(song, 2, 2));
    CHECK(core::connect(song, 1, 0));
    // The order doesn't matter.
    REQUIRE(core::disconnect(song, 3, 1));
    CHECK(core::connect(song, 3, 1));
}

TEST_CASE("links can lead to controllers") {
    core::Project song;
    song.modules = {make_output({}), make_effect("Sound2Ctl", {}, {}), make_effect("Echo", {}, {}),
                    make_effect("Feedback", {}, {}), make_effect("Feedback", {}, {})};
    CHECK(core::connect(song, 1, 2, 3));
    CHECK_FALSE(core::connect(song, 1, 2, 3));
    CHECK_FALSE(core::connected(song, 1, 2));
    CHECK(core::connect(song, 1, 2, 5)); // Another controller.
    CHECK(core::connect(song, 1, 2));    // And the whole module.
    CHECK(song.modules[2]->inputs == std::vector{1, 1, 1});
    CHECK(song.modules[2]->input_targets == std::vector{3, 5});
    CHECK_FALSE(core::connect(song, 1, 0, 1)); // The output has none.
    CHECK_FALSE(core::connect(song, 1, 3, 256));
    CHECK_FALSE(core::connect(song, 1, 3, -1));
    CHECK_FALSE(core::connect(song, 2, 1, 1)); // A loop, of whatever kind.
    CHECK_FALSE(core::connect(song, 2, 1));
    // Values aren't delayed between two Feedback modules, so there it is a loop too.
    CHECK(core::connect(song, 3, 4, 1));
    CHECK_FALSE(core::connect(song, 4, 3, 1));

    CHECK(core::disconnect(song, 1, 2, 5));
    CHECK_FALSE(core::disconnect(song, 1, 2, 5));
    CHECK(core::connected(song, 1, 2, 3));
    CHECK(core::connected(song, 1, 2));
    CHECK(core::connect(song, 3, 2)); // Takes the free place, but not its controller.
    CHECK(song.modules[2]->inputs == std::vector{1, 3, 1});
    CHECK(song.modules[2]->input_targets == std::vector{3, 0});

    // Copies have the same links.
    const std::vector<std::size_t> both{1, 2};
    const auto pasted = core::paste_modules(song, core::copy_modules(song, both), 0, 0);
    REQUIRE(pasted.size() == 2);
    CHECK(core::connected(song, pasted[0], pasted[1], 3));
    CHECK(core::connected(song, pasted[0], pasted[1]));
    const auto receiver = core::duplicate_modules(song, std::vector<std::size_t>{2}, 0, 0);
    REQUIRE(receiver.size() == 1);
    CHECK(core::connected(song, 1, receiver[0], 3));
    const auto sender = core::duplicate_modules(song, std::vector<std::size_t>{1}, 0, 0);
    REQUIRE(sender.size() == 1);
    CHECK(core::connected(song, sender[0], 2, 3));
    CHECK(core::detach_modules(song, both));
    CHECK(core::connected(song, 1, 2, 3));
    CHECK_FALSE(core::connected(song, 1, receiver[0], 3));
}

TEST_CASE("a link keeps its place among the outputs of its module") {
    core::Project song;
    song.modules = {make_output({}), make_generator(), make_effect("Echo", {}, {}),
                    make_effect("Delay", {}, {}), make_effect("Loop", {}, {})};
    const auto ports = [&] {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> result;
        for (const auto& link : core::output_links(song)) {
            if (link.from == 1) {
                result.emplace_back(link.port, link.to);
            }
        }
        return result;
    };
    using Ports = std::vector<std::pair<std::uint32_t, std::uint32_t>>;
    // As in a file from before there were ports.
    for (const std::size_t to : {2U, 3U, 0U}) {
        song.modules[to]->inputs = {1};
    }
    CHECK(ports() == Ports{{0, 2}, {1, 3}, {2, 0}});
    REQUIRE(core::disconnect(song, 1, 2));
    CHECK(ports() == Ports{{1, 3}, {2, 0}});
    REQUIRE(core::connect(song, 1, 4));
    CHECK(ports() == Ports{{0, 4}, {1, 3}, {2, 0}});
    REQUIRE(core::connect(song, 1, 2));
    CHECK(ports() == Ports{{0, 4}, {1, 3}, {2, 0}, {3, 2}});
    REQUIRE(core::remove_module(song, 3));
    CHECK(ports() == Ports{{0, 4}, {2, 0}, {3, 2}});

    // Two links can't have the same place, and numbers can be nonsense.
    song.modules[4]->input_ports = {3};
    song.modules[2]->input_ports = {3, 7};
    song.modules[0]->input_ports = {-5};
    CHECK(ports() == Ports{{0, 4}, {1, 0}, {3, 2}});
    song.modules[2]->input_ports = {2000000000};
    CHECK(ports().size() == 3);
}

TEST_CASE("a new module doesn't inherit the events of a deleted one") {
    core::Project song;
    CHECK(core::add_module(song, make_generator()) == 1); // Slot 0 belongs to the output.
    song.modules[0] = make_output({1});
    CHECK(core::add_module(song, make_generator()) == 2);
    auto pattern = core::make_pattern(1, 1);
    *core::cell(pattern, 0, 0) = tests::note(60, 1);
    core::add_pattern(song, pattern, 0, 0);
    REQUIRE(core::remove_module(song, 1));
    REQUIRE(core::remove_module(song, 2));
    CHECK(song.modules[0]->inputs == std::vector{Module::no_link});
    CHECK_FALSE(core::remove_module(song, 0));
    CHECK_FALSE(core::remove_module(song, 1));
    CHECK(core::add_module(song, make_generator()) == 2);
    CHECK(core::add_module(song, make_generator()) == 3);
}

TEST_CASE("several patterns are moved, cloned and deleted together") {
    core::Project song;
    REQUIRE(core::add_pattern(song, column({1}), 0, 0) == 0);
    REQUIRE(core::add_pattern(song, column({2}), 10, 32) == 1);
    REQUIRE(core::clone_pattern(song, 0, 20, 0) == 2);
    const std::vector<std::size_t> some{2, 0, 0, 99};
    CHECK(core::move_patterns(song, some, 4, -32));
    CHECK(song.patterns[0].x == 4);
    CHECK(song.patterns[1].x == 10);
    CHECK(song.patterns[2].x == 24);
    CHECK(song.patterns[2].y == -32);
    CHECK_FALSE(core::move_patterns(song, some, 0, 0));
    CHECK_FALSE(core::move_patterns(song, std::vector<std::size_t>{99}, 4, 0));

    SUBCASE("they keep their distance at the limits") {
        CHECK(core::move_patterns(song, some, std::numeric_limits<std::int32_t>::max(), 0));
        CHECK(song.patterns[2].x == core::EditLimits::position);
        CHECK(song.patterns[0].x == core::EditLimits::position - 20);
        CHECK_FALSE(core::move_patterns(song, some, 1, 0));
        // One from a file can be anywhere, and only comes back.
        song.patterns[1].x = std::numeric_limits<std::int32_t>::min();
        const std::vector<std::size_t> far{1};
        CHECK_FALSE(core::move_patterns(song, far, -1, 0));
        CHECK(core::move_patterns(song, far, 5, 0));
    }
    SUBCASE("clone and detach") {
        CHECK(core::clone_patterns(song, some, 100, 0) == std::vector<std::size_t>{3, 4});
        CHECK(std::get<core::PatternClone>(song.patterns[4].content).source == 0);
        CHECK(song.patterns[4].x == 124);
        CHECK(core::detach_clones(song, std::vector<std::size_t>{0, 1, 4}));
        CHECK(std::holds_alternative<core::Pattern>(song.patterns[4].content));
        CHECK_FALSE(core::detach_clones(song, std::vector<std::size_t>{0, 1, 4}));
    }
    SUBCASE("delete") {
        CHECK(core::remove_patterns(song, some));
        CHECK(song.pattern_for_slot(0) == nullptr);
        CHECK(song.pattern_for_slot(1) != nullptr);
        CHECK(song.pattern_for_slot(2) == nullptr);
        CHECK_FALSE(core::remove_patterns(song, some));
    }
}

TEST_CASE("copied patterns don't depend on the song") {
    core::Project song;
    REQUIRE(core::add_pattern(song, column({1}), 0, 0) == 0);
    REQUIRE(core::add_pattern(song, column({2}), 10, 0) == 1);
    REQUIRE(core::clone_pattern(song, 0, 20, 0) == 2);
    REQUIRE(core::clone_pattern(song, 0, 30, 0) == 3);
    const auto clip = core::copy_patterns(song, std::vector<std::size_t>{3, 1, 2});
    REQUIRE(clip.patterns.size() == 3);
    core::Project other;
    REQUIRE(core::add_pattern(other, column({9}), 0, 0) == 0);
    CHECK(core::paste_patterns(other, clip, -10, 32) == std::vector<std::size_t>{1, 2, 3});
    CHECK(notes(*other.pattern_for_slot(1)) == std::vector{2});
    CHECK(notes(*other.pattern_for_slot(2)) == std::vector{1});
    CHECK(std::get<core::PatternClone>(other.patterns[3].content).source == 2);
    CHECK(other.patterns[1].x == 0);
    CHECK(other.patterns[3].x == 20);
    CHECK(other.patterns[3].y == 32);
    CHECK(core::paste_patterns(other, {}, 0, 0).empty());
}

TEST_CASE("several modules are moved, copied, detached and deleted together") {
    // 1 -> 2 -> 3 -> 0, and 1 -> 3 as the second of its inputs.
    core::Project song;
    song.modules = {make_output({3}), make_generator(), make_effect("Echo", {}, {1}),
                    make_effect("Delay", {}, {2, 1})};
    const auto inputs = [&](std::size_t slot) { return song.modules[slot]->inputs; };
    using Inputs = std::vector<std::int32_t>;
    const std::vector<std::size_t> middle{3, 2, 2, 50};

    SUBCASE("move") {
        CHECK(core::move_modules(song, middle, 5, -5));
        CHECK(song.modules[2]->x == 5);
        CHECK(song.modules[3]->y == -5);
        CHECK(song.modules[1]->x == 0);
    }
    SUBCASE("copy and paste") {
        const auto clip = core::copy_modules(song, std::vector<std::size_t>{0, 2, 3});
        REQUIRE(clip.modules.size() == 2); // Not the output.
        REQUIRE(core::remove_modules(song, std::vector<std::size_t>{0, 1, 2, 3}));
        CHECK(song.modules[0]);
        song.modules.resize(1);
        CHECK(core::paste_modules(song, clip, 7, 0) == std::vector<std::size_t>{1, 2});
        CHECK(inputs(1) == Inputs{Module::no_link});
        CHECK(inputs(2) == Inputs{1, Module::no_link});
        CHECK(song.modules[2]->x == 7);
        CHECK(core::paste_modules(song, {}, 0, 0).empty());
    }
    SUBCASE("duplicates have the same links") {
        CHECK(core::duplicate_modules(song, middle, 1, 1) == std::vector<std::size_t>{4, 5});
        CHECK(inputs(4) == Inputs{1});
        CHECK(inputs(5) == Inputs{4, 1});
        CHECK(inputs(0) == Inputs{3, 5});
        CHECK(inputs(3) == Inputs{2, 1});
        std::vector<std::uint32_t> receivers;
        for (const auto& link : core::output_links(song)) {
            if (link.from == 1) {
                receivers.push_back(link.to); // By port: the old ones keep theirs.
            }
        }
        CHECK(receivers == std::vector<std::uint32_t>{2, 3, 4, 5});
        CHECK(core::duplicate_modules(song, std::vector<std::size_t>{0}, 1, 1).empty());
    }
    SUBCASE("detach") {
        CHECK(core::detach_modules(song, middle));
        CHECK(inputs(0) == Inputs{Module::no_link});
        CHECK(inputs(2) == Inputs{Module::no_link});
        CHECK(inputs(3) == Inputs{2, Module::no_link});
        CHECK_FALSE(core::detach_modules(song, middle));
    }
    SUBCASE("looks") {
        const std::vector<std::size_t> some{1, 2, 99};
        song.modules[2]->scale = 0xFFFFFFFF; // From a file.
        CHECK(core::resize_modules(song, some, 32));
        CHECK(song.modules[1]->scale == 288);
        CHECK(song.modules[2]->scale == core::EditLimits::largest_module);
        CHECK(song.modules[3]->scale == 256);
        CHECK(core::resize_modules(song, some, -2000000000));
        CHECK(song.modules[1]->scale == core::EditLimits::smallest_module);
        CHECK_FALSE(core::resize_modules(song, some, -32));

        CHECK(core::set_module_color(song, some, core::Color{1, 2, 3}));
        CHECK((song.modules[2]->color == core::Color{1, 2, 3}));
        CHECK_FALSE(song.modules[3]->color);
        CHECK_FALSE(core::set_module_color(song, some, core::Color{1, 2, 3}));
        CHECK(core::set_module_color(song, some, std::nullopt));
        CHECK_FALSE(song.modules[1]->color);

        CHECK(core::set_module_layer(song, some, 7));
        CHECK(song.modules[1]->layer == 7);
        CHECK_FALSE(core::set_module_layer(song, some, 7));
        CHECK_FALSE(core::set_module_layer(song, some, 8));
        CHECK_FALSE(core::set_module_layer(song, some, -1));
        CHECK(core::set_module_picture(song, some, core::ModulePicture::stereo));
        CHECK(song.modules[1]->picture == core::ModulePicture::stereo);
        CHECK_FALSE(core::set_module_picture(song, some, core::ModulePicture::stereo));
        CHECK(core::set_module_picture(song, some, std::nullopt));
        CHECK_FALSE(song.modules[1]->picture.has_value());
    }
    SUBCASE("a copy doesn't take the place of a deleted module that has notes") {
        auto pattern = core::make_pattern(1, 1);
        *core::cell(pattern, 0, 0) = tests::note(60, 2);
        core::add_pattern(song, pattern, 0, 0);
        REQUIRE(core::remove_modules(song, std::vector<std::size_t>{2}));
        CHECK(core::duplicate_modules(song, std::vector<std::size_t>{1}, 0, 0) ==
              std::vector<std::size_t>{4});
    }
}

TEST_CASE("patterns are muted, sliced and found by their line") {
    using core::PatternSlot;
    core::Project song;
    core::add_pattern(song, core::make_pattern(1, 16), 0, 0);
    core::add_pattern(song, core::make_pattern(1, 16), 8, 32);
    core::clone_pattern(song, 0, 32, 0);
    const std::vector<std::size_t> slots{0, 1, 99};
    CHECK(core::set_pattern_flag(song, slots, PatternSlot::flag_mute, true));
    CHECK_FALSE(core::set_pattern_flag(song, slots, PatternSlot::flag_mute, true));
    CHECK(song.patterns[1].flags == PatternSlot::flag_mute);
    CHECK_FALSE(song.has_solo_pattern());
    core::set_pattern_flag(song, std::vector<std::size_t>{2}, PatternSlot::flag_solo, true);
    CHECK(song.has_solo_pattern());
    const auto copies = core::clone_patterns(song, slots, 100, 0);
    REQUIRE(copies.size() == 2);
    CHECK(song.patterns[copies[0]].flags == (PatternSlot::flag_clone | PatternSlot::flag_mute));
    CHECK(core::unmute_patterns(song));
    CHECK_FALSE(core::unmute_patterns(song));
    CHECK(song.patterns[2].flags == PatternSlot::flag_clone);
    core::remove_patterns(song, copies);

    CHECK(core::pattern_at(song, 10, 1) == 1);
    CHECK(core::pattern_at(song, 10, 0) == 0);
    CHECK(core::pattern_at(song, 10, 2) == 0); // The nearest row.
    CHECK(core::pattern_at(song, 20, 0) == 1);
    CHECK_FALSE(core::pattern_at(song, 24, 0));
    CHECK_FALSE(core::pattern_at(song, -1, 99));

    CHECK(core::slice_patterns(song, slots, 0).empty());
    CHECK(core::slice_patterns(song, slots, 16) == std::vector<std::size_t>{3}); // At the end of 0.
    CHECK(song.patterns[3].x == 16);
    CHECK(song.pattern_for_slot(1)->lines == 8);
    CHECK(core::song_end(song) == 48);
    CHECK_FALSE(core::slice_is_heard(song, 0, 0));
    core::cell(*core::pattern_for_slot(song, 0), 0, 3)->effect = 0x24; // Names a line.
    CHECK(core::slice_is_heard(song, 0, 8));
    core::cell(*core::pattern_for_slot(song, 0), 0, 3)->effect = 0x39; // Moves a whole track.
    CHECK(core::slice_is_heard(song, 0, 8));
}

TEST_CASE("icons differ and are symmetric") {
    const auto icon = core::make_icon(1);
    CHECK(icon != core::make_icon(2));
    int set = 0;
    for (int y = 0; y < core::IconPixel::side; ++y) {
        for (int x = 0; x < core::IconPixel::side; ++x) {
            const bool on = core::IconPixel(x, y).in(icon);
            set += on ? 1 : 0;
            CHECK(on == core::IconPixel(15 - x, y).in(icon));
        }
    }
    CHECK(set > 0);
}
