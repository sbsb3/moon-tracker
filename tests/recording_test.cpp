// Plays live while a song is recorded, and compares the pattern with what was played.

#include "core/edit.h"
#include "editor/recording.h"
#include "engine/player.h"
#include "tests/allocation_counter.h"
#include "tests/song_writer.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <ostream> // doctest prints strings with it.
#include <vector>

using namespace tracker;
using namespace tracker::tests;
using engine::MidiMessage;
using engine::Performed;
using engine::Player;

namespace {

/// 48000 Hz, 125 BPM and 6 ticks: a tick is 960 frames and a line 5760.
constexpr std::size_t line_frames = 5760;
constexpr std::size_t block = 64;

std::shared_ptr<const core::Project> shared(core::Project song) {
    return std::make_shared<const core::Project>(std::move(song));
}

/// A square wave that begins and stops at once.
core::Project instrument() {
    return make_song({make_output({1}), make_generator({128, 2, 128, 0, 0, 8, 0, 1})});
}

std::vector<float> render(Player& player, std::size_t frames, std::size_t* allocations = nullptr) {
    std::vector<float> left(frames);
    std::vector<float> right(frames);
    for (std::size_t i = 0; i < frames; i += block) {
        const auto count = std::min(block, frames - i);
        const auto before = thread_allocation_count();
        player.render(std::span(left).subspan(i, count), std::span(right).subspan(i, count));
        if (allocations != nullptr) {
            *allocations += thread_allocation_count() - before;
        }
    }
    return left;
}

std::vector<Performed> performed(Player& player) {
    std::vector<Performed> events;
    Performed event;
    while (player.next_performed(event)) {
        events.push_back(event);
    }
    return events;
}

/// Where sound begins and ends, with gaps of less than half a line left out.
std::vector<std::size_t> edges(const std::vector<float>& sound) {
    std::vector<std::size_t> result;
    std::size_t last = 0;
    bool on = false;
    for (std::size_t i = 0; i < sound.size(); ++i) {
        if (std::fabs(sound[i]) > 0.001F) {
            if (!on) {
                result.push_back(i);
            }
            on = true;
            last = i;
        } else if (on && i - last > 400) {
            result.push_back(last);
            on = false;
        }
    }
    return result;
}

Performed played(Performed::Type type, int number, int value, std::int64_t line, double part,
                 modules::NoteId id = 0) {
    return {.type = type,
            .number = static_cast<std::uint8_t>(number),
            .value = static_cast<std::uint16_t>(value),
            .module = 1,
            .note = id,
            .position = {line, static_cast<std::uint32_t>(part * 65536)}};
}

using enum Performed::Type;

} // namespace

TEST_CASE("notes and controllers are recorded and play back at the same times") {
    const auto song = instrument(); // Without a pattern: recording needs none.
    Player player(shared(song), {.sample_rate = 48000});
    engine::MidiMap map;
    map.add_notes(1);
    map.controllers = {{.number = 7, .module = 1, .controller = 1}}; // Volume.
    player.set_midi_map(map);
    CHECK(player.record(1));
    player.play();

    std::size_t allocations = 0;
    std::vector<float> live;
    const auto until = [&](double line) {
        const auto target = static_cast<std::size_t>(line * line_frames) / block * block;
        const auto more = render(player, target - live.size(), &allocations);
        live.insert(live.end(), more.begin(), more.end());
    };
    const auto midi = [&](int status, int first, int second) {
        CHECK(
            player.send_midi({{static_cast<std::uint8_t>(status), static_cast<std::uint8_t>(first),
                               static_cast<std::uint8_t>(second)},
                              3}));
    };
    until(1.3);
    midi(0x90, 60, 100);
    until(2.7);
    midi(0x80, 60, 0);
    until(4.1);
    const auto id = player.note_on(1, 72, modules::max_velocity);
    until(5.4);
    midi(0xB0, 7, 0); // Silent, until half a line later.
    until(5.9);
    midi(0xB0, 7, 100);
    until(7.55);
    player.note_off(1, id);
    until(9);
    CHECK(player.status().playing); // There is no end while recording.
    CHECK(allocations == 0);

    const auto events = performed(player);
    CHECK(events.size() == 6);
    CHECK(std::ranges::all_of(events, [](const auto& event) { return event.take == 1; }));
    auto copy = song;
    const auto recorded = editor::add_recording(copy, events, 9, 6, 0, {}, 0);
    REQUIRE(recorded.slot);
    CHECK(recorded.notes == 2);
    CHECK(recorded.changes == 2);
    CHECK(recorded.left_out == 0);
    CHECK(copy.patterns[*recorded.slot].x == 0);
    const auto& pattern = *copy.pattern_for_slot(*recorded.slot);
    CHECK(pattern.lines == 32);
    CHECK(pattern.tracks == 3); // One for the notes, and two for changes on the same line.
    CHECK(pattern.event_at(0, 1).velocity == 101);
    CHECK(pattern.event_at(0, 4).velocity == 0);

    Player again(shared(copy), {.sample_rate = 48000});
    again.play();
    const auto expected = edges(live);
    const auto actual = edges(render(again, live.size()));
    REQUIRE(expected.size() == 6);
    REQUIRE(actual.size() == expected.size());
    for (std::size_t i = 0; i < actual.size(); ++i) {
        CAPTURE(i);
        // Half a step of the delay effects, and what the wave takes to rise and fall.
        CHECK(std::llabs(static_cast<long long>(actual[i]) - static_cast<long long>(expected[i])) <
              static_cast<long long>(line_frames / 64 + 60));
    }
}

TEST_CASE("only what is played while recording is reported") {
    auto song = instrument();
    place(song, make_pattern(1, 4), 0);
    Player player(shared(song), {.sample_rate = 48000});
    player.note_on(1, 60, 256);
    render(player, line_frames);
    player.record(1); // Nothing plays yet, so there is no time.
    player.note_on(1, 61, 256);
    render(player, line_frames);
    CHECK(performed(player).empty());
    player.play(2);
    player.automate(1, 1, 0x4000);
    render(player, line_frames * 3);
    player.set_project(shared(song)); // An edit changes nothing.
    render(player, line_frames * 3);
    player.automate(1, 1, 0x5000);
    render(player, block);
    auto events = performed(player);
    REQUIRE(events.size() == 2);
    CHECK(events[0].position.line == 2);
    CHECK(events[0].position.part == 0);
    CHECK(events[1].position.line == 8); // Beyond the end of the song.
    CHECK(events[1].value == 0x5000);
    player.record(0);
    player.automate(1, 1, 0);
    render(player, line_frames);
    CHECK(performed(player).empty());
    CHECK_FALSE(player.status().playing); // Now the song has an end again.

    player.record(2);
    player.play();
    for (int i = 0; i < 6; ++i) { // More than the queue holds.
        for (int j = 0; j < 1000; ++j) {
            player.automate(1, 1, 0);
        }
        render(player, block);
    }
    CHECK(performed(player).size() == 4096);
    CHECK(player.take_lost() == 6000 - 4096);
    CHECK(player.take_lost() == 0);
}

TEST_CASE("effects can't jump or stop while recording") {
    auto song = instrument();
    auto pattern = make_pattern(1, 4);
    tests::cell(pattern, 0, 1) = effect(0x31, 0);
    tests::cell(pattern, 0, 2) = effect(0x30, 0);
    place(song, pattern, 0);
    Player player(shared(song), {.sample_rate = 48000});
    player.record(1);
    player.play();
    render(player, line_frames * 10 + block);
    CHECK(player.status().line == 10);
}

TEST_CASE("the metronome clicks on beats, whatever the block size") {
    const auto listen = [](std::size_t frames) {
        Player player(shared(instrument()), {.sample_rate = 48000});
        player.set_metronome(4, 2);
        player.record(1);
        player.play();
        std::vector<float> left(line_frames * 10);
        std::vector<float> right(left.size());
        for (std::size_t i = 0; i < left.size(); i += frames) {
            const auto count = std::min(frames, left.size() - i);
            player.render(std::span(left).subspan(i, count), std::span(right).subspan(i, count));
        }
        CHECK(left == right);
        return left;
    };
    const auto sound = listen(256);
    CHECK(sound == listen(7));
    const auto clicks = edges(sound);
    REQUIRE(clicks.size() == 6);
    CHECK(clicks[0] < 5);
    CHECK(clicks[2] - line_frames * 4 < 5);
    CHECK(clicks[4] - line_frames * 8 < 5);
}

TEST_CASE("notes that can't share a track get their own") {
    const auto song = instrument();
    const std::vector events{
        played(note_on, 60, 256, 1, 0.0, 1),   // Until the next one begins.
        played(note_on, 62, 128, 3, 0.5, 2),   // At the same time.
        played(note_off, 0, 0, 3, 0.5, 1),     //
        played(note_on, 64, 256, 4, 0.0, 3),   // While another one sounds.
        played(note_off, 0, 0, 4, 0.25, 3),    // Shorter than a line.
        played(note_off, 0, 0, 5, 0.25, 2),    //
        played(note_on, 65, 256, 5, 0.75, 4),  // Later on the line where one ends; never let go.
        played(controller, 2, 0x100, 5, 0.0),  //
        played(controller, 2, 0x200, 5, 0.01), // The same tick.
        played(controller, 2, 0x300, 5, 0.9),  //
        played(controller, 3, 0x400, 5, 0.9),  //
    };
    auto copy = song;
    const editor::RecordOptions exact{.fit_to_grid = false};
    auto result = editor::add_recording(copy, events, 8, 6, 0, exact, 0);
    REQUIRE(result.slot);
    CHECK(result.notes == 4);
    CHECK(result.changes == 3);
    CHECK(copy.patterns[*result.slot].x == 1);
    const auto* pattern = copy.pattern_for_slot(*result.slot);
    CHECK(pattern->lines == 8);
    CHECK(pattern->tracks == 3 + 2 + 1);
    const auto off = [](int delay) {
        core::NoteEvent event;
        event.note = core::NoteEvent::note_off;
        event.effect = static_cast<std::uint8_t>(delay);
        return event;
    };
    const auto with = [](core::NoteEvent event, int delay) {
        event.effect = static_cast<std::uint8_t>(delay);
        return event;
    };
    CHECK(pattern->event_at(0, 0) == note(61, 1));
    CHECK(pattern->event_at(0, 2) == with(note(63, 1, 65), 0x50));
    CHECK(pattern->event_at(1, 3) == note(65, 1));
    CHECK(pattern->event_at(1, 4) == off(0));
    CHECK(pattern->event_at(0, 4) == off(0x48));
    CHECK(pattern->event_at(2, 4) == with(note(66, 1), 0x58)); // Both others end on this line.
    CHECK(pattern->event_at(2, 7) == off(0));
    CHECK(pattern->event_at(3, 4) == control(2, 0x200, 1));
    CHECK(pattern->event_at(4, 4) == with(control(2, 0x300, 1), 0x5D));
    CHECK(pattern->event_at(5, 4) == with(control(3, 0x400, 1), 0x5D));
}

TEST_CASE("recordings keep to ticks if the song's delays do") {
    auto song = instrument();
    song.whole_tick_delays = true;
    const std::vector events{
        played(note_on, 60, 256, 0, 0.0, 1),  played(note_off, 0, 0, 1, 0.45, 1),
        played(note_on, 62, 256, 2, 0.3, 2),  played(note_off, 0, 0, 4, 0.05, 2),
        played(note_on, 64, 256, 5, 0.95, 3), // Nearer to the next line.
    };
    const auto result = editor::add_recording(song, events, 8, 6, 0, {.fit_to_grid = false}, 0);
    REQUIRE(result.slot);
    const auto* pattern = song.pattern_for_slot(*result.slot);
    CHECK(pattern->event_at(0, 0) == note(61, 1));
    // 0.45 of six ticks is nearest to 3, and 0.3 to 2, which is step 11 of 32, rounded up.
    CHECK(pattern->event_at(0, 1).effect == 0x50);
    CHECK(pattern->event_at(0, 2).effect == 0x4B);
    CHECK(pattern->event_at(0, 4).effect == 0);
    CHECK(pattern->event_at(0, 6) == note(65, 1));
}

TEST_CASE("quantized recordings have no delays and few tracks") {
    const auto song = instrument();
    const std::vector events{
        played(note_on, 60, 256, 33, 0.4, 1), played(note_off, 0, 0, 33, 0.45, 1),
        played(note_on, 62, 256, 33, 0.6, 2), played(note_off, 0, 0, 36, 0.4, 2),
        played(controller, 1, 1, 40, 0.1),    played(controller, 1, 2, 40, 0.4),
        played(controller, 1, 3, 40, 0.6),    played(controller, 1, 4, 64, 0.6),
    };
    auto copy = song;
    const auto result = editor::add_recording(copy, events, 70, 6, 0, {true, true, true}, 0);
    REQUIRE(result.slot);
    CHECK(copy.patterns[*result.slot].x == 32);
    const auto* pattern = copy.pattern_for_slot(*result.slot);
    CHECK(pattern->lines == 64);
    CHECK(pattern->tracks == 2);
    CHECK(std::ranges::all_of(pattern->events, [](const auto& e) { return e.effect == 0; }));
    CHECK(pattern->event_at(0, 1) == note(61, 1));
    CHECK(pattern->event_at(0, 2) == note(63, 1));
    CHECK(pattern->event_at(0, 4).note == core::NoteEvent::note_off);
    CHECK(pattern->event_at(1, 8) == control(1, 2, 1));
    CHECK(pattern->event_at(1, 9) == control(1, 3, 1));
    CHECK(pattern->event_at(1, 33) == control(1, 4, 1));
}

TEST_CASE("a note between two keys is recorded with its pitch") {
    auto song = instrument();
    auto event = played(note_on, 60, 256, 0, 0.5, 1);
    event.bend = -100;
    const auto result = editor::add_recording(song, std::vector{event}, 2, 6, 0, {}, 0);
    REQUIRE(result.slot);
    const auto cell = song.pattern_for_slot(*result.slot)->event_at(0, 0);
    CHECK(cell.note == core::NoteEvent::set_pitch);
    CHECK(cell.value == 0x7800 - 60 * 256 + 100);
    CHECK(cell.effect == 0x50); // The delay doesn't use the value.
}

TEST_CASE("a recording finds a free row and leaves out what makes no sense") {
    auto song = instrument();
    place_in_row(song, make_pattern(1, 32), 0, 0);
    place_in_row(song, make_pattern(1, 32), 16, 1);
    place_in_row(song, make_pattern(1, 32), 32, 2);
    const std::vector one{played(controller, 1, 1, 3, 0.0)};
    auto copy = song;
    auto result = editor::add_recording(copy, one, 4, 6, 0, {}, 0);
    REQUIRE(result.slot);
    CHECK(copy.patterns[*result.slot].supertrack() == 2);

    auto odd = std::vector{played(note_off, 0, 0, 3, 0.0, 9), played(controller, 0, 1, 3, 0.0),
                           played(note_on, 127, 256, 3, 0.0, 1), played(controller, 1, 1, -5, 0.0)};
    odd.push_back(one[0]);
    odd.back().module = 7; // Deleted meanwhile.
    copy = song;
    CHECK_FALSE(editor::add_recording(copy, odd, 4, 6, 0, {}, 0).slot);
    CHECK((copy == song));
    CHECK_FALSE(editor::add_recording(copy, {}, 4, 6, 0, {}, 0).slot);

    // More than a pattern can hold.
    std::vector<Performed> many;
    for (int i = 0; i < 300; ++i) {
        many.push_back(played(note_on, 60, 256, 0, 0.0, static_cast<modules::NoteId>(i + 1)));
    }
    many.push_back(played(controller, 1, 1, 100000, 0.0));
    result = editor::add_recording(copy, many, 100001, 6, 0, {}, 0);
    REQUIRE(result.slot);
    CHECK(copy.pattern_for_slot(*result.slot)->lines == core::EditLimits::lines);
    CHECK(result.notes + result.left_out == 301);
}
