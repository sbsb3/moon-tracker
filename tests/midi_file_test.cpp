// Reading and writing MIDI files, also damaged ones.

#include "formats/midi_file.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <vector>

using namespace tracker;
using formats::MidiEvent;

namespace {

std::vector<std::byte> bytes(std::initializer_list<int> values) {
    std::vector<std::byte> result;
    for (const int value : values) {
        result.push_back(static_cast<std::byte>(value));
    }
    return result;
}

/// A file with one track and 96 ticks in a quarter.
std::vector<std::byte> with_track(std::initializer_list<int> track, int division_high = 0,
                                  int division_low = 96) {
    auto file = bytes({'M',
                       'T',
                       'h',
                       'd',
                       0,
                       0,
                       0,
                       6,
                       0,
                       0,
                       0,
                       1,
                       division_high,
                       division_low,
                       'M',
                       'T',
                       'r',
                       'k',
                       0,
                       0,
                       0,
                       static_cast<int>(track.size())});
    const auto data = bytes(track);
    file.insert(file.end(), data.begin(), data.end());
    return file;
}

formats::MidiFile example() {
    formats::MidiFile file;
    file.ticks_per_quarter = 768;
    file.length = 1'000'000;
    file.tempos = {{0, 500'000}, {300, 1}, {900'000, 0xFFFFFF}};
    file.time_signature = formats::MidiTimeSignature{6, 3};
    file.tracks = {{"Song", {}},
                   {"Lead",
                    {{0, 0x90, 0, 60, 100},
                     {127, 0x80, 0, 60, 0},
                     {128, 0xC0, 3, 7, 0},
                     {20'000, 0xE0, 15, 1, 127},
                     {999'999, 0xD0, 2, 5, 0}}}};
    return file;
}

} // namespace

TEST_CASE("a MIDI file is read as it was written") {
    const auto file = example();
    const auto read = formats::read_midi(formats::write_midi(file));
    REQUIRE(read.value.has_value());
    CHECK(read.issues.empty());
    CHECK((*read.value == file));
}

TEST_CASE("MIDI events can leave out their status") {
    const auto read = formats::read_midi(with_track({0,    0x91, 60,   100,            // Note on.
                                                     0x81, 0x00, 60,   0,              // Again.
                                                     0,    0xF0, 2,    1,   0xF7,      // Exclusive.
                                                     5,    0xFF, 1,    2,   'h',  'i', // Text.
                                                     0,    0xC2, 9,                    // Program.
                                                     1,    10,                         // Again.
                                                     4,    0xFF, 0x2F, 0}));
    REQUIRE(read.value.has_value());
    CHECK(read.issues.empty());
    CHECK((read.value->tracks[0].events == std::vector<MidiEvent>{{0, 0x90, 1, 60, 100},
                                                                  {128, 0x90, 1, 60, 0},
                                                                  {133, 0xC0, 2, 9, 0},
                                                                  {134, 0xC0, 2, 10, 0}}));
    CHECK(read.value->length == 138);
}

TEST_CASE("MIDI files that count frames get a tempo of their own") {
    // 25 frames of 40 parts. The tempo inside doesn't count.
    const auto read = formats::read_midi(
        with_track({0, 0xFF, 0x51, 3, 1, 1, 1, 0, 0x90, 60, 1, 0, 0xFF, 0x2F, 0}, 0xE7, 40));
    REQUIRE(read.value.has_value());
    CHECK(read.value->ticks_per_quarter == 1000);
    CHECK((read.value->tempos == std::vector<formats::MidiTempo>{{0, 1'000'000}}));
    CHECK_FALSE(formats::read_midi(with_track({0, 0xFF, 0x2F, 0}, 0x81, 40)).value.has_value());
    CHECK_FALSE(formats::read_midi(with_track({0, 0xFF, 0x2F, 0}, 0, 0)).value.has_value());
}

TEST_CASE("a damaged MIDI track keeps what comes before") {
    for (const auto& file :
         {with_track({0, 0x90, 60, 100, 1, 0x90, 0x80, 1}), with_track({0, 0x90, 60, 100, 1, 0xF5}),
          with_track({0, 0x90, 60, 100, 0xFF, 0xFF, 0xFF, 0xFF, 0x7F}),
          with_track({0, 0x90, 60, 100, 0, 0xFF, 1, 0x7F, 0}),
          with_track({0, 0x90, 60, 100, 0, 0xF0, 1, 0, 0, 60, 1})}) {
        const auto read = formats::read_midi(file);
        REQUIRE(read.value.has_value());
        CHECK_FALSE(read.issues.empty());
        CHECK(read.value->tracks[0].events.size() == 1);
    }
    // Without a status before it, data means nothing.
    CHECK_FALSE(formats::read_midi(with_track({0, 60, 100})).issues.empty());
}

TEST_CASE("a MIDI file can be cut anywhere") {
    const auto whole = formats::write_midi(example());
    for (std::size_t size = 0; size < whole.size(); ++size) {
        CAPTURE(size);
        const auto read = formats::read_midi(std::span(whole).first(size));
        CHECK((!read.value || !read.issues.empty()));
        CHECK((read.value || !read.error.empty()));
    }
    CHECK_FALSE(formats::is_midi_file(std::span(whole).first(3)));
}
