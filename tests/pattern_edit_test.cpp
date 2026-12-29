#include "core/edit.h"
#include "core/pattern_edit.h"
#include "editor/time_grid.h"
#include "tests/song_writer.h"

#include <doctest/doctest.h>

#include <cstdint>
#include <ostream> // doctest prints strings with it.
#include <variant>
#include <vector>

using namespace tracker;
using core::Block;
using core::Columns;
using core::Field;
using core::NoteEvent;

namespace {

/// A pattern with one track.
core::Pattern column(const std::vector<int>& notes) {
    auto pattern = core::make_pattern(1, static_cast<std::uint32_t>(notes.size()));
    for (std::size_t i = 0; i < notes.size(); ++i) {
        pattern.events[i].note = static_cast<std::uint8_t>(notes[i]);
    }
    return pattern;
}

std::vector<int> values(const core::Pattern& pattern, Field field, std::uint32_t track = 0) {
    std::vector<int> result;
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        result.push_back(static_cast<int>(core::field_value(pattern.event_at(track, line), field)));
    }
    return result;
}

std::vector<int> notes(const core::Pattern& pattern) { return values(pattern, Field::note); }

/// A controller change on the first and last line.
core::Pattern ramp(std::uint32_t lines, int first, int last) {
    auto pattern = core::make_pattern(1, lines);
    *core::cell(pattern, 0, 0) = tests::control(3, first, 1);
    *core::cell(pattern, 0, lines - 1) = tests::control(3, last, 1);
    return pattern;
}

constexpr Block whole{0, 0, 1000, 100000}; // More than there is.

} // namespace

TEST_CASE("only the chosen columns are copied, cleared and pasted") {
    const NoteEvent full{61, 65, 2, 3, 4, 5};
    auto pattern = core::make_pattern(2, 2);
    *core::cell(pattern, 0, 0) = full;
    *core::cell(pattern, 1, 0) = {70, 0, 9, 8, 7, 6};
    Columns columns(Field::note);
    columns.toggle(Field::value);
    const auto clip = core::copy_block(pattern, {0, 0, 1, 1}, columns);
    CHECK(clip.events[0] == NoteEvent{61, 0, 0, 0, 0, 5});
    core::paste(pattern, 1, 0, clip);
    CHECK(pattern.event_at(1, 0) == NoteEvent{61, 0, 9, 8, 7, 5});
    core::clear_block(pattern, {0, 0, 1, 1}, columns);
    CHECK(pattern.event_at(0, 0) == NoteEvent{0, 65, 2, 3, 4, 0});
}

TEST_CASE("pasting can leave alone what is there") {
    auto pattern = core::make_pattern(1, 4);
    *core::cell(pattern, 0, 0) = {61, 0, 2, 0, 0, 0};
    *core::cell(pattern, 0, 1) = {0, 0, 0, 1, 0, 9};
    *core::cell(pattern, 0, 2) = {NoteEvent::set_pitch, 0, 2, 0, 0, 100};
    core::Clip clip{1, 4, {4, NoteEvent{30, 40, 5, 6, 7, 8}}};
    core::paste_and_mix(pattern, 0, 0, clip);
    CHECK(pattern.event_at(0, 0) == NoteEvent{61, 0, 2, 6, 7, 8});
    CHECK(pattern.event_at(0, 1) == NoteEvent{30, 40, 5, 1, 0, 9});
    CHECK(pattern.event_at(0, 2) == NoteEvent{NoteEvent::set_pitch, 0, 2, 0, 0, 100});
    CHECK(pattern.event_at(0, 3) == clip.events[3]);
    core::paste_and_mix(pattern, 5, 9, clip); // Outside.
    CHECK(pattern.events.size() == 4);
}

TEST_CASE("lines are shifted, reversed and spread") {
    auto pattern = column({1, 2, 3, 4, 5});
    core::shift_block(pattern, {0, 1, 1, 3}, Columns::all(), 1);
    CHECK(notes(pattern) == std::vector{1, 4, 2, 3, 5});
    core::shift_block(pattern, {0, 1, 1, 3}, Columns::all(), -7);
    CHECK(notes(pattern) == std::vector{1, 2, 3, 4, 5});
    core::shift_block(pattern, whole, Columns::all(), INT64_MIN);
    core::shift_block(pattern, whole, Columns::all(), INT64_MIN % 5 * -1);
    CHECK(notes(pattern) == std::vector{1, 2, 3, 4, 5});
    core::shift_block(pattern, whole, Columns(Field::velocity), 1);
    CHECK(notes(pattern) == std::vector{1, 2, 3, 4, 5});
    core::reverse_block(pattern, {0, 0, 1, 4}, Columns::all());
    CHECK(notes(pattern) == std::vector{4, 3, 2, 1, 5});

    pattern = column({1, 2, 3, 0, 0, 0, 0, 0, 9});
    CHECK(core::place_evenly(pattern, {0, 0, 1, 8}));
    CHECK(notes(pattern) == std::vector{1, 0, 2, 0, 0, 3, 0, 0, 9});
    CHECK_FALSE(core::place_evenly(pattern, {0, 3, 1, 2}));
    CHECK_FALSE(core::place_evenly(pattern, {5, 0, 1, 2}));
}

TEST_CASE("values are replaced and effects are set") {
    auto pattern = column({61, 0, 128, 61});
    CHECK(core::replace_in_block(pattern, {0, 1, 1, 3}, Field::note, 61, 62));
    CHECK(notes(pattern) == std::vector{61, 0, 128, 62});
    CHECK_FALSE(core::replace_in_block(pattern, whole, Field::note, 7, 8));
    CHECK_FALSE(core::replace_in_block(pattern, whole, Field::note, 61, 61));
    CHECK(core::replace_in_block(pattern, whole, Field::module, 0, 3)); // Not in the empty cell.
    CHECK(values(pattern, Field::module) == std::vector{3, 0, 3, 3});

    CHECK(core::set_effect(pattern, whole, 0x1C, 2, true));
    CHECK(values(pattern, Field::effect) == std::vector{0x1C, 0, 0, 0x1C});
    pattern.events[1].note = NoteEvent::set_pitch;
    CHECK(core::set_effect(pattern, whole, 0x40, 0, false));
    CHECK(values(pattern, Field::effect) == std::vector{0x40, 0, 0x40, 0x40});
    CHECK_FALSE(core::set_effect(pattern, {0, 2, 1, 1}, 0x40, 0, true));
}

TEST_CASE("set pitch is transposed with the notes") {
    auto pattern = column({61, NoteEvent::set_pitch});
    pattern.events[1].value = core::pitch_value(61);
    CHECK(pattern.events[1].value == 15360);
    CHECK(core::transpose_block(pattern, whole, 2));
    CHECK(pattern.events[1].value == core::pitch_value(63));
    CHECK_FALSE(core::transpose_block(pattern, {0, 1, 1, 1}, -63));
    CHECK_FALSE(core::transpose_block(pattern, {0, 1, 1, 1}, INT32_MIN));
    CHECK_FALSE(core::transpose_block(pattern, {0, 1, 1, 1}, INT32_MAX));
}

TEST_CASE("transitions have a curve, a step, repeats and noise") {
    const auto after = [](core::Transition transition, std::uint32_t lines = 5) {
        auto pattern = ramp(lines, 0, 800);
        CHECK(core::interpolate(pattern, whole, Columns(Field::value), transition));
        return values(pattern, Field::value);
    };
    using core::Curve;
    CHECK(after({}) == std::vector{0, 200, 400, 600, 800});
    CHECK(after({.curve = Curve::slow_start}) == std::vector{0, 50, 200, 450, 800});
    CHECK(after({.curve = Curve::slow_end}) == std::vector{0, 350, 600, 750, 800});
    CHECK(after({.curve = Curve::s_shape}) == std::vector{0, 125, 400, 675, 800});
    CHECK(after({.ping_pong = true}) == std::vector{0, 400, 800, 400, 0});
    CHECK(after({.repeats = 2}) == std::vector{0, 400, 0, 400, 800});
    CHECK(after({.step = 2}) == std::vector{0, 0, 400, 0, 800});
    CHECK(after({.step = 0}) == std::vector{0, 200, 400, 600, 800});
    CHECK(after({.step = 0xFFFFFFFF}) == std::vector{0, 0, 0, 0, 800});
    CHECK(after({.repeats = 0}) == std::vector{0, 200, 400, 600, 800});

    const auto noisy = after({.noise = 0.01, .seed = 5}, 200);
    CHECK(noisy == after({.noise = 0.01, .seed = 5}, 200));
    CHECK(noisy != after({.noise = 0.01, .seed = 6}, 200));
    for (std::size_t i = 0; i < noisy.size(); ++i) {
        const double plain = 800.0 * static_cast<double>(i) / 199.0;
        CHECK(noisy[i] >= 0);
        CHECK(noisy[i] <= plain + 329);
        CHECK(noisy[i] >= plain - 329);
    }
}

TEST_CASE("notes and velocities are interpolated too") {
    auto pattern = core::make_pattern(1, 5);
    *core::cell(pattern, 0, 0) = {61, 129, 2, 0, 0, 0};
    *core::cell(pattern, 0, 4) = {65, 1, 2, 0, 0, 0};
    CHECK_FALSE(core::interpolate(pattern, whole, Columns(Field::value)));
    CHECK(core::interpolate(pattern, whole, Columns(Field::velocity)));
    CHECK(pattern.event_at(0, 1) == NoteEvent{0, 97, 0, 0, 0, 0});
    CHECK(core::interpolate(pattern, whole, Columns(Field::note)));
    CHECK(pattern.event_at(0, 1) == NoteEvent{62, 97, 2, 0, 0, 0});
    CHECK(notes(pattern) == std::vector{61, 62, 63, 64, 65});
}

TEST_CASE("an envelope multiplies what is there") {
    auto pattern = core::make_pattern(1, 3);
    *core::cell(pattern, 0, 0) = {61, 0, 2, 1, 0, 0x4000};
    *core::cell(pattern, 0, 1) = {61, 65, 2, 0, 0, 0};
    *core::cell(pattern, 0, 2) = {0, 0, 0, 1, 0, 0x8000};
    CHECK(core::apply_envelope(pattern, whole, Columns::all(), {}, 1.0, 0.0));
    CHECK(pattern.event_at(0, 0) == NoteEvent{61, 129, 2, 1, 0, 0x4000});
    CHECK(pattern.event_at(0, 1) == NoteEvent{61, 33, 2, 0, 0, 0});
    CHECK(pattern.event_at(0, 2) == NoteEvent{0, 0, 0, 1, 0, 0});
    CHECK(core::apply_envelope(pattern, {0, 0, 1, 1}, Columns::all(), {}, 10.0, 0.0));
    CHECK(pattern.event_at(0, 0) == NoteEvent{61, 129, 2, 1, 0, 0x8000});
    CHECK_FALSE(core::apply_envelope(pattern, whole, Columns(Field::module), {}, 1.0, 0.0));
}

TEST_CASE("patterns are halved and doubled") {
    auto pattern = column({1, 2, 0, 4, 5});
    CHECK(core::shrink_pattern(pattern));
    CHECK(notes(pattern) == std::vector{1, 4, 5});
    CHECK(core::expand_pattern(pattern));
    CHECK(notes(pattern) == std::vector{1, 0, 4, 0, 5, 0});
    auto single = column({1});
    CHECK_FALSE(core::shrink_pattern(single));
    auto longest = core::make_pattern(1, core::EditLimits::lines);
    CHECK_FALSE(core::expand_pattern(longest));
    auto largest = core::make_pattern(256, 1024);
    CHECK_FALSE(core::expand_pattern(largest));
}

TEST_CASE("a pattern is split with its clones") {
    core::Project song;
    auto pattern = column({1, 2, 3, 4, 5});
    pattern.name = "a";
    core::add_pattern(song, pattern, 10, 32);
    core::clone_pattern(song, 0, 100, 0);
    core::add_pattern(song, column({7}), 0, 0);
    const auto rest = core::slice_pattern(song, 1, 2); // By way of the clone.
    REQUIRE(rest);
    REQUIRE(song.patterns.size() == 5);
    CHECK(notes(*song.pattern_for_slot(0)) == std::vector{1, 2});
    CHECK(song.pattern_for_slot(1) == song.pattern_for_slot(0));
    CHECK(notes(*song.pattern_for_slot(*rest)) == std::vector{3, 4, 5});
    CHECK(song.pattern_for_slot(3) == song.pattern_for_slot(4));
    CHECK(song.pattern_for_slot(3)->name == "a");
    CHECK(song.patterns[3].x == 12);
    CHECK(song.patterns[3].y == 32);
    CHECK(song.patterns[*rest].x == 102);
    CHECK(std::holds_alternative<core::PatternClone>(song.patterns[*rest].content));
    CHECK_FALSE(core::slice_pattern(song, 0, 0));
    CHECK_FALSE(core::slice_pattern(song, 0, 2));
    CHECK_FALSE(core::slice_pattern(song, 99, 1));
}

TEST_CASE("the time grid comes from the song and from effects") {
    using editor::LineMark;
    using enum LineMark;
    core::Project song;
    CHECK(editor::grid_of(song) == editor::TimeGrid{4, 4});
    song.grid_beat = 3;
    song.grid_bar = 2;
    CHECK(editor::grid_of(song) == editor::TimeGrid{3, 2});
    song.grid_beat = 0; // Makes no sense.
    song.grid_bar = 99;
    CHECK(editor::grid_of(song) == editor::TimeGrid{1, 32});

    auto pattern = core::make_pattern(2, 10);
    CHECK(editor::line_marks(pattern, {3, 2}) ==
          std::vector{bar, none, none, beat, none, none, bar, none, none, beat});
    *core::cell(pattern, 1, 4) = tests::effect(0x0F, 0xF002);
    *core::cell(pattern, 0, 6) = tests::effect(0x0F, 0xF100);
    *core::cell(pattern, 0, 7) = tests::effect(0x0F, 0xF000); // Not a grid.
    CHECK(editor::line_marks(pattern, {3, 2}) ==
          std::vector{bar, none, none, beat, bar, none, beat, none, beat, none});
}

TEST_CASE("controllers are written into cells that have room") {
    using core::Control;
    auto pattern = core::make_pattern(2, 3);
    const auto at = [&](std::uint32_t track, std::uint32_t line) {
        return pattern.event_at(track, line);
    };
    CHECK(core::write_control(pattern, 0, 0, 4, {7, 0x1234}));
    CHECK(at(0, 0) == core::NoteEvent{0, 0, 5, 7, 0, 0x1234});
    CHECK(core::write_control(pattern, 0, 0, 3, {8, 1})); // In place of the first.
    CHECK(at(0, 0) == core::NoteEvent{0, 0, 4, 8, 0, 1});

    *core::cell(pattern, 1, 0) = tests::note(50, 3);
    CHECK_FALSE(core::write_control(pattern, 1, 0, 4, {7, 1})); // Another module's note.
    CHECK(at(1, 0) == tests::note(50, 3));
    CHECK(core::write_control(pattern, 1, 0, 3, {7, 1}));
    CHECK(at(1, 0).note == tests::note(50, 3).note);
    *core::cell(pattern, 0, 1) = tests::effect(0x11, 0x20);
    CHECK_FALSE(core::write_control(pattern, 0, 1, 3, {7, 1}));
    CHECK_FALSE(core::write_control(pattern, 2, 0, 3, {7, 1}));
    CHECK_FALSE(core::write_control(pattern, 0, 2, 3, {0, 1}));
    CHECK_FALSE(core::write_control(pattern, 0, 2, 0xFFFF, {1, 1}));

    // Three cells are free.
    const auto before = pattern;
    const std::vector<Control> controls{{1, 10}, {2, 20}, {3, 30}, {4, 40}};
    CHECK_FALSE(core::write_controls(pattern, 0, 0, 3, controls));
    CHECK_FALSE(core::write_controls(pattern, 0, 0, 3, {}));
    CHECK(pattern == before);
    CHECK(core::write_controls(pattern, 0, 0, 3, std::span(controls).first(3)));
    CHECK(at(1, 1) == core::NoteEvent{0, 0, 4, 1, 0, 10});
    CHECK(at(0, 2) == core::NoteEvent{0, 0, 4, 2, 0, 20});
    CHECK(at(1, 2) == core::NoteEvent{0, 0, 4, 3, 0, 30});
}
