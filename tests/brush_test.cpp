// The brush: chords, blocks, drawing, playing and files.

#include "editor/brush.h"
#include "modules/module.h"

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <ostream> // doctest prints strings with it.
#include <vector>

using namespace tracker;
using core::Columns;
using core::NoteEvent;
using editor::Brush;

namespace {

NoteEvent note(int number, int velocity = 0, int module = 2) {
    return {.note = static_cast<std::uint8_t>(number),
            .velocity = static_cast<std::uint8_t>(velocity),
            .module = static_cast<std::uint16_t>(module)};
}

/// Two tracks and three lines, with everything in each cell.
core::Clip block() {
    core::Clip clip{2, 3, {}, Columns::all()};
    for (int i = 0; i < 6; ++i) {
        clip.events.push_back({static_cast<std::uint8_t>(40 + i), 100, 2, 1, 0,
                               static_cast<std::uint16_t>(0x1000 * i)});
    }
    return clip;
}

} // namespace

TEST_CASE("a brush holds the last chord") {
    Brush brush;
    CHECK(brush.empty());
    CHECK_FALSE(brush.has_note(0));
    brush.release(49); // Nothing was held.
    brush.press(note(49));
    brush.press(note(53));
    brush.release(49);
    brush.press(note(56, 80)); // Still the same chord, because 53 is held.
    brush.press(note(56));     // On another keyboard.
    CHECK(brush.clip().tracks == 3);
    CHECK(brush.clip().lines == 1);
    CHECK((brush.clip().events == std::vector{note(49), note(53), note(56, 80)}));
    brush.release(53);
    brush.release(56);
    brush.press(note(58)); // 56 is still held on one of them.
    CHECK(brush.clip().tracks == 4);
    brush.release(56);
    brush.release(58);
    CHECK(brush.clip().tracks == 4); // It stays after the keys are up.
    brush.press(note(60));
    CHECK((brush.clip().events == std::vector{note(60)}));
    CHECK(brush.has_note(60));
    brush.forget_held();
    brush.press(note(61));
    CHECK((brush.clip().events == std::vector{note(61)}));

    CHECK_FALSE(brush.set({1, 2, {{}, {}}, Columns::all()}));
    CHECK_FALSE(brush.set({}));
    CHECK(brush.has_note(61)); // It is as before.
    CHECK(brush.set(block()));
    CHECK(brush.has_note(41));
    CHECK_FALSE(brush.has_note(42)); // On the second line.
    brush.press(note(62));
    CHECK(brush.clip().lines == 1);
}

TEST_CASE("a brush repeats itself up and down from where it began") {
    Brush brush;
    auto pattern = core::make_pattern(4, 16);
    const auto untouched = pattern;
    brush.draw(pattern, 0, 0, 0, Columns::all());
    CHECK((pattern == untouched)); // It is empty.
    REQUIRE(brush.set(block()));
    for (std::uint32_t line = 0; line < 16; ++line) {
        brush.draw(pattern, 1, line, 7, Columns::all());
    }
    for (std::uint32_t line = 0; line < 16; ++line) {
        const auto row = (line + 9 - 7) % 3;
        CHECK(pattern.event_at(0, line) == NoteEvent{});
        CHECK(pattern.event_at(1, line) == brush.clip().events[std::size_t{row} * 2]);
        CHECK(pattern.event_at(2, line) == brush.clip().events[std::size_t{row} * 2 + 1]);
        CHECK(pattern.event_at(3, line) == NoteEvent{});
    }
    // At the edges, what doesn't fit is left out.
    pattern = untouched;
    brush.draw(pattern, 3, 15, 15, Columns::all());
    brush.draw(pattern, 9, 15, 15, Columns::all());
    brush.draw(pattern, 0, 99, 15, Columns::all());
    CHECK(pattern.event_at(3, 15) == brush.clip().events[0]);
    *core::cell(pattern, 3, 15) = {};
    CHECK((pattern == untouched));

    // Only the columns that both the brush and the user have chosen.
    auto clip = block();
    clip.columns.toggle(core::Field::velocity);
    REQUIRE(brush.set(clip));
    auto columns = Columns(core::Field::note);
    columns.toggle(core::Field::velocity);
    brush.draw(pattern, 0, 0, 0, columns);
    CHECK(pattern.event_at(0, 0) == NoteEvent{.note = 40});
}

TEST_CASE("the notes of cells are found, also between two keys") {
    const std::vector<NoteEvent> cells{
        note(61, 0),
        note(1, 65, 0), // Without a module.
        {},
        {.velocity = 9, .module = 2},
        note(NoteEvent::note_off),
        {.note = NoteEvent::set_pitch, .velocity = 1, .module = 3, .value = 0x7800 - 60 * 256 - 90},
        {.note = NoteEvent::set_pitch, .module = 3, .value = 0x7800 - 60 * 256 + 90},
        {.note = NoteEvent::set_pitch, .module = 3, .value = 0xFFFF},
        {.note = NoteEvent::set_pitch, .module = 3, .value = 0},
    };
    using Notes = std::vector<editor::AudibleNote>;
    CHECK((editor::audible_notes(cells, 7) == Notes{{1, 60, 0, 256},
                                                    {7, 0, 0, 128},
                                                    {2, 60, 90, 0},
                                                    {2, 60, -90, 256},
                                                    {2, 0, 0x7800 - 0xFFFF, 256},
                                                    {2, 120, 0, 256}}));
}

TEST_CASE("a brush is saved and opened, and other files are refused") {
    const auto clip = block();
    auto file = editor::write_brush(clip);
    REQUIRE(file.error.empty());
    const auto read = editor::read_brush(file.bytes);
    REQUIRE(read.clip);
    CHECK(read.clip->tracks == 2);
    CHECK(read.clip->lines == 3);
    CHECK((read.clip->events == clip.events));

    CHECK_FALSE(editor::read_brush({}).clip);
    CHECK_FALSE(editor::read_brush({}).error.empty());
    for (std::size_t size = 0; size < file.bytes.size(); size += 7) { // Must not crash.
        static_cast<void>(editor::read_brush(std::span(file.bytes).first(size)));
    }
    const auto empty = editor::write_brush({1, 1, {{}}, Columns::all()});
    REQUIRE(empty.error.empty());
    CHECK_FALSE(editor::read_brush(empty.bytes).clip);
    CHECK_FALSE(editor::read_brush(empty.bytes).error.empty());
}
