// Songs made of MIDI files, and MIDI files made of songs.

#include "core/edit.h"
#include "editor/midi_export.h"
#include "editor/midi_import.h"
#include "editor/module_types.h"
#include "formats/project_file.h"
#include "tests/song_writer.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <ostream> // doctest prints strings with it.
#include <tuple>
#include <utility>
#include <vector>

using namespace tracker;
using namespace tracker::tests;
using formats::MidiEvent;

namespace {

constexpr std::uint8_t on = MidiEvent::note_on;
constexpr std::uint8_t off = MidiEvent::note_off;
constexpr std::uint8_t change = MidiEvent::control_change;

/// 480 ticks are a quarter, and 120 a line.
formats::MidiFile file_with(std::vector<MidiEvent> events, std::uint64_t length = 1920) {
    formats::MidiFile file;
    file.length = length;
    file.tracks = {{"Song", {}}, {"Lead", std::move(events)}};
    return file;
}

core::Project import(const formats::MidiFile& file) {
    auto song = editor::song_from_midi(file);
    REQUIRE(song.value.has_value());
    CHECK(formats::write_project(*song.value).error.empty());
    return std::move(*song.value);
}

editor::MidiExport export_song(const core::Project& song) {
    return editor::midi_from_song(std::make_shared<const core::Project>(song));
}

core::NoteEvent cell_of(const core::Project& song, std::size_t slot, std::uint32_t track,
                        std::uint32_t line) {
    const auto* const pattern = song.pattern_for_slot(slot);
    REQUIRE(pattern != nullptr);
    return pattern->event_at(track, line);
}

} // namespace

TEST_CASE("notes of a MIDI file go into a pattern") {
    const auto song = import(file_with({{0, on, 0, 60, 127},
                                        {240, off, 0, 60, 0},
                                        {300, on, 0, 64, 64}, // Half a line late.
                                        {480, off, 0, 64, 0}}));
    CHECK(song.name == "Song");
    CHECK(song.bpm == 120);
    REQUIRE(song.modules.size() == 2);
    CHECK(song.modules[1]->type == "Generator");
    CHECK(song.modules[1]->name == "Lead");
    CHECK(core::connected(song, 1, 0));
    REQUIRE(song.patterns.size() == 1);
    CHECK(song.pattern_for_slot(0)->lines == 64);
    CHECK(song.pattern_for_slot(0)->name == "Lead");
    CHECK(cell_of(song, 0, 0, 0) == core::NoteEvent{61, 0, 2, 0, 0, 0});
    // Takes another track, because the line has the end of the first one.
    CHECK(cell_of(song, 0, 0, 2).note == core::NoteEvent::note_off);
    CHECK(cell_of(song, 0, 1, 2) == core::NoteEvent{65, 65, 2, 0, 0x50, 0});
    CHECK(cell_of(song, 0, 1, 4).note == core::NoteEvent::note_off);
}

TEST_CASE("the tempo and the bars of a MIDI file are kept") {
    auto file = file_with({{0, on, 0, 60, 100}, {1920 * 9, on, 0, 60, 0}});
    file.length = 1920 * 9;
    file.tempos = {{0, 600'000}, {240, 400'000}, {1920 * 8, 400'000}, {1920 * 8 + 130, 300'000}};
    file.time_signature = formats::MidiTimeSignature{3, 2};
    const auto song = import(file);
    CHECK(song.bpm == 100);
    CHECK(song.grid_beat == 4);
    CHECK(song.grid_bar == 3);
    REQUIRE(song.patterns.size() == 3);
    CHECK(song.pattern_for_slot(0)->lines == 48);
    CHECK(cell_of(song, 0, 0, 2) == core::NoteEvent{0, 0, 0, 0, 0x1F, 150});
    CHECK(song.patterns[1].x == 96);
    CHECK(cell_of(song, 1, 0, 33) == core::NoteEvent{0, 0, 0, 0, 0x1F, 200});
    // The note lasts nine whole notes, so its pattern isn't cut.
    CHECK(song.patterns[2].x == 0);
    CHECK(song.pattern_for_slot(2)->lines == 144);
}

TEST_CASE("patterns of a MIDI file are cut where nothing sounds") {
    // One note ends just at the cut, and the next one far behind it sounds over another cut.
    const auto song = import(file_with({{120 * 60, on, 0, 60, 100},
                                        {120 * 64, off, 0, 60, 0},
                                        {120 * 250, on, 0, 62, 100},
                                        {120 * 258, off, 0, 62, 0}},
                                       120 * 400));
    REQUIRE(song.patterns.size() == 2);
    CHECK(song.patterns[0].x == 0);
    CHECK(song.pattern_for_slot(0)->lines == 64);
    CHECK(song.patterns[1].x == 192);
    CHECK(song.pattern_for_slot(1)->lines == 128);
    CHECK(song.patterns[0].y == song.patterns[1].y);
}

TEST_CASE("pedal, volume and panning of a MIDI file are used") {
    const auto song = import(file_with({{0, change, 0, 7, 50},
                                        {0, change, 0, 10, 0},
                                        {0, change, 0, 64, 127},
                                        {0, on, 0, 60, 100},
                                        {120, off, 0, 60, 0},
                                        {480, change, 0, 64, 0},
                                        {600, change, 0, 7, 100},
                                        {960, on, 0, 60, 100},
                                        {1200, off, 0, 60, 0}}));
    CHECK(song.modules[1]->controllers[0] == 32); // A quarter of 128.
    CHECK(song.modules[1]->controllers[2] == 0);
    CHECK(cell_of(song, 0, 0, 1).note == 0);
    CHECK(cell_of(song, 0, 0, 4).note == core::NoteEvent::note_off);
    CHECK(cell_of(song, 0, 1, 5) == core::NoteEvent{0, 0, 2, 1, 0, 0x4000});
}

TEST_CASE("each channel of a MIDI track gets a module") {
    auto file = file_with({{0, on, 0, 60, 100},
                           {0, on, 9, 38, 100},
                           {0, on, 3, 40, 100},
                           {100, 0xC0, 0, 3, 0},
                           {100, 0xE0, 0, 0, 0x50}});
    file.tracks[1].name = "Fl\xF6te"; // Latin-1.
    const auto result = editor::song_from_midi(file);
    REQUIRE(result.value.has_value());
    CHECK(result.issues.size() == 2); // Instruments and bends.
    const auto& song = *result.value;
    REQUIRE(song.modules.size() == 4);
    CHECK(song.modules[1]->name == "Fl\xC3\xB6te 1");
    CHECK(song.modules[3]->type == "DrumSynth");
    REQUIRE(song.patterns.size() == 3);
    CHECK(cell_of(song, 2, 0, 0).note == 4 * 12 + 7 + 1); // The snare drum of the fifth kit.
    CHECK_FALSE(editor::song_from_midi(file_with({{0, change, 0, 7, 1}})).value.has_value());

    file.tracks.erase(file.tracks.begin()); // Now the first track plays.
    CHECK(import(file).name.empty());
}

TEST_CASE("a hostile MIDI file doesn't make a huge song") {
    std::vector<MidiEvent> events;
    for (std::uint64_t i = 0; i < 20'000; ++i) {
        events.push_back({i * 120 * 64, on, 0, 60, 100}); // Each lasts until the next one.
        events.push_back({i * 120 * 64 + 1, off, 0, 60, 0});
    }
    for (int i = 0; i < 20'000; ++i) {
        events.push_back({events.back().time, on, 0, static_cast<std::uint8_t>(i % 128), 100});
    }
    const auto result = editor::song_from_midi(file_with(std::move(events)));
    REQUIRE(result.value.has_value());
    CHECK_FALSE(result.issues.empty());
    CHECK(result.value->patterns.size() <= 8192);
}

TEST_CASE("the notes of a song become a MIDI file") {
    auto song = make_song({make_output({1}), make_generator({128, 0, 128, 0, 0, 8, 0, 1, 0})});
    song.name = "Test";
    song.bpm = 125;
    auto pattern = make_pattern(1, 8);
    tests::cell(pattern, 0, 0) = note(61, 1); // MIDI counts from 0.
    tests::cell(pattern, 0, 2) = {.note = core::NoteEvent::note_off};
    tests::cell(pattern, 0, 3) = {.note = 65, .velocity = 65, .module = 2, .effect = 0x50};
    tests::cell(pattern, 0, 4) = {.effect = 0x1F, .value = 150};
    place(song, pattern, 0);
    const auto result = export_song(song);
    REQUIRE(result.error.empty());
    CHECK(result.notes.empty());
    const auto& file = result.file;
    CHECK(file.ticks_per_quarter == 768); // 192 for each line.
    CHECK(file.length == 8 * 192);
    CHECK((file.tempos == std::vector<formats::MidiTempo>{{0, 480'000}, {4 * 192, 400'000}}));
    CHECK((file.time_signature == formats::MidiTimeSignature{4, 2}));
    REQUIRE(file.tracks.size() == 2);
    CHECK(file.tracks[0].name == "Test");
    CHECK((file.tracks[1].events == std::vector<MidiEvent>{{0, on, 0, 60, 127},
                                                           {2 * 192, off, 0, 60, 0},
                                                           {3 * 192 + 96, on, 0, 64, 64},
                                                           {8 * 192, off, 0, 64, 0}}));
}

TEST_CASE("muted patterns and modules aren't in the MIDI file") {
    const auto generator = make_generator({128, 0, 128, 0, 0, 8, 0, 1, 0});
    auto song = make_song({make_output({1, 2}), generator, generator});
    song.modules[2]->flags |= core::Module::flag_mute;
    auto pattern = make_pattern(2, 4);
    tests::cell(pattern, 0, 0) = note(50, 1);
    tests::cell(pattern, 1, 0) = note(70, 2);
    place(song, pattern, 0);
    const auto result = export_song(song);
    REQUIRE(result.file.tracks.size() == 1);
    CHECK(result.file.tracks[0].events.size() == 2);
    song.patterns[0].flags |= core::PatternSlot::flag_mute;
    CHECK_FALSE(export_song(song).error.empty());
    CHECK_FALSE(export_song(make_song({make_output({})})).error.empty());
}

TEST_CASE("a song that repeats for ever ends in a MIDI file") {
    auto song = make_song({make_output({1}), make_generator({128, 0, 128, 0, 0, 8, 0, 1, 0})});
    auto pattern = make_pattern(1, 4);
    tests::cell(pattern, 0, 0) = note(50, 1);
    tests::cell(pattern, 0, 3) = {.effect = 0x31, .value = 0};
    place(song, pattern, 0);
    const auto result = export_song(song);
    REQUIRE(result.error.empty());
    CHECK(result.file.length == 4 * 192);
    CHECK(result.file.tracks[0].events.size() == 2);
}

TEST_CASE("a MIDI file survives the way into a song and back") {
    auto file = file_with({{0, change, 0, 7, 80},
                           {0, on, 0, 60, 127},
                           {0, on, 0, 64, 127},
                           {480, off, 0, 60, 0},
                           {480, off, 0, 64, 0},
                           {480, on, 0, 67, 64},
                           {600, change, 0, 10, 100},
                           {975, off, 0, 67, 0}});
    file.tracks.push_back({"Drums", {}});
    for (const auto key :
         {std::uint8_t{36}, std::uint8_t{38}, std::uint8_t{42}, std::uint8_t{46}}) {
        file.tracks.back().events.push_back({key * std::uint64_t{120}, on, 9, key, 127});
        file.tracks.back().events.push_back({(key + 1) * std::uint64_t{120}, off, 9, key, 0});
    }
    file.tempos = {{0, 500'000}, {960, 400'000}};
    const auto result = export_song(import(file));
    REQUIRE(result.error.empty());
    CHECK(result.notes.empty());
    CHECK((result.file.tempos == std::vector<formats::MidiTempo>{{0, 500'000}, {1536, 400'000}}));
    REQUIRE(result.file.tracks.size() == file.tracks.size());
    for (std::size_t i = 0; i < file.tracks.size(); ++i) {
        CAPTURE(i);
        CHECK(result.file.tracks[i].name == file.tracks[i].name);
        auto expected = file.tracks[i].events;
        auto found = result.file.tracks[i].events;
        for (auto& event : expected) {
            event.time = event.time * 768 / 480;
        }
        const auto order = [](const MidiEvent& a, const MidiEvent& b) {
            return std::tuple(a.time, a.type, a.first) < std::tuple(b.time, b.type, b.first);
        };
        std::ranges::sort(expected, order);
        std::ranges::sort(found, order);
        CHECK((found == expected));
    }
}
