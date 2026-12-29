// Songs made of XM and MOD files.

#include "core/edit.h"
#include "editor/instrument.h"
#include "editor/song_import.h"
#include "editor/xm_import.h"
#include "engine/engine.h"
#include "formats/project_file.h"
#include "tests/xm_data.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <ostream> // doctest prints strings with it.
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace tracker;
using namespace tracker::tests;
using core::NoteEvent;
using formats::XmCell;

namespace {

core::Project import(const std::vector<std::byte>& file, std::size_t issues = 0) {
    auto song = editor::read_any_song(file);
    REQUIRE_MESSAGE(song.value.has_value(), song.error);
    CHECK(song.issues.size() == issues);
    CHECK(formats::write_project(*song.value).error.empty());
    return std::move(*song.value);
}

core::Project import(const formats::XmSong& song, std::size_t issues = 0) {
    return import(write_xm(song), issues);
}

NoteEvent cell_of(const core::Project& song, std::size_t slot, std::uint32_t track,
                  std::uint32_t line) {
    const auto* const pattern = song.pattern_for_slot(slot);
    REQUIRE(pattern != nullptr);
    return pattern->event_at(track, line);
}

std::uint32_t tracks_of(const core::Project& song) { return song.pattern_for_slot(0)->tracks; }

/// Both channels one after the other, and the loudest value of each line.
struct Rendered {
    std::vector<float> left;
    std::vector<float> right;
    std::size_t line = 0; ///< Frames, at 6 ticks and 125 BPM.

    [[nodiscard]] float peak(std::size_t number) const {
        float result = 0;
        // Without the ends of the line, where volumes still move.
        for (std::size_t i = number * line + line / 3; i < (number + 1) * line - line / 6; ++i) {
            result = std::max({result, std::abs(left[i]), std::abs(right[i])});
        }
        return result;
    }
    /// Steps upwards through 0 in a line.
    [[nodiscard]] int waves(std::size_t number) const {
        int count = 0;
        for (std::size_t i = number * line + 1; i < (number + 1) * line; ++i) {
            count += left[i - 1] <= 0 && left[i] > 0 ? 1 : 0;
        }
        return count;
    }
};

Rendered render(const core::Project& song, std::size_t lines) {
    constexpr std::uint32_t rate = 48000;
    engine::Engine engine(std::make_shared<const core::Project>(song), {.sample_rate = rate});
    engine.start();
    Rendered result;
    result.line = rate * 60 / 125 / 24 * 6;
    result.left.resize(result.line * lines);
    result.right.resize(result.line * lines);
    constexpr std::size_t block = 480;
    for (std::size_t i = 0; i < result.left.size(); i += block) {
        engine.render(std::span(result.left).subspan(i, block),
                      std::span(result.right).subspan(i, block));
    }
    return result;
}

} // namespace

TEST_CASE("notes and instruments of an XM song are kept") {
    const auto song = import(small_xm(
        2, 4, {{49, 1, 0, 0, 0}, {}, {0, 0, 0x30, 0, 0}, {50, 2, 0, 0, 0}, {97, 0, 0, 0, 0}}));
    CHECK(song.name == "Test");
    CHECK(song.has_supertracks());
    REQUIRE(song.modules.size() == 3);
    CHECK(song.modules[1]->type == "Sampler");
    CHECK(song.modules[1]->name == "Lead");
    CHECK(song.modules[2]->name == "Pad");
    CHECK(core::connected(song, 1, 0));
    CHECK(core::connected(song, 2, 0));
    CHECK(editor::read_envelope(*song.modules[2], editor::EnvelopeKind::volume).on);
    REQUIRE(song.patterns.size() == 1);
    CHECK(song.pattern_for_slot(0)->lines == 4);
    CHECK((song.pattern_for_slot(0)->appearance & core::Pattern::flag_keep_notes) != 0);
    CHECK(tracks_of(song) == 2);
    CHECK(cell_of(song, 0, 0, 0) == NoteEvent{49, 0, 2, 0, 0, 0});
    CHECK(cell_of(song, 0, 0, 1) == NoteEvent{0, 65, 0, 0, 0, 0});
    CHECK(cell_of(song, 0, 0, 2) == NoteEvent{NoteEvent::note_off, 0, 0, 0, 0, 0});
    // The sample has half the volume.
    CHECK(cell_of(song, 0, 1, 1) == NoteEvent{50, 65, 3, 0, 0, 0});
}

TEST_CASE("a pattern that sounds the same again becomes a clone") {
    auto file = small_xm(1, 64, {{49, 1, 0, 0, 0}, {0, 0, 0, 0xF, 6}});
    file.orders = {0, 1, 0, 0};
    file.restart = 2;
    file.patterns.push_back({32, {{0, 0, 0x20, 0, 0}}});
    const auto song = import(file);
    REQUIRE(song.patterns.size() == 4);
    CHECK(song.patterns[1].x == 64);
    CHECK(song.patterns[2].x == 96);
    CHECK((song.patterns[2].flags & core::PatternSlot::flag_clone) != 0);
    CHECK((song.patterns[3].flags & core::PatternSlot::flag_clone) != 0);
    CHECK(song.restart_line == 96);
}

TEST_CASE("jumps and loops of an XM song are played through") {
    // Rows 1 and 2 are played three times, and row 4 leads to row 2 of the second pattern.
    auto file =
        small_xm(1, 8, {{}, {49, 1, 0, 0xE, 0x60}, {0, 0, 0, 0xE, 0x62}, {}, {0, 0, 0, 0xD, 0x02}});
    file.orders = {0, 1};
    file.patterns.push_back({4, {{}, {}, {}, {0, 0, 0, 0xB, 1}}});
    const auto song = import(file);
    REQUIRE(song.patterns.size() == 3);
    CHECK(song.pattern_for_slot(0)->lines == 9);
    for (const std::uint32_t line : {1U, 3U, 5U}) {
        CHECK(cell_of(song, 0, 0, line).note == 49);
    }
    CHECK(song.pattern_for_slot(1)->lines == 2);
    // The jump goes to the start of the second pattern, which hasn't been played. Then it repeats
    // from what has.
    CHECK(song.pattern_for_slot(2)->lines == 2);
    CHECK(song.restart_line == 9);
}

TEST_CASE("a row of an XM song can be repeated") {
    const auto song = import(small_xm(1, 2, {{49, 1, 0, 0xE, 0xE2}, {50, 1, 0, 0, 0}}));
    CHECK(song.pattern_for_slot(0)->lines == 4);
    CHECK(cell_of(song, 0, 0, 1) == NoteEvent{});
    CHECK(cell_of(song, 0, 0, 3).note == 50);
}

TEST_CASE("slides of an XM song lead to the exact pitch") {
    // Up by 5 times 8/16 of a semitone, then to a note.
    const auto song = import(
        small_xm(1, 4, {{49, 1, 0, 0, 0}, {0, 0, 0, 1, 8}, {52, 1, 0, 3, 4}, {0, 0, 0, 3, 0}}));
    const auto pitch = [](double note) {
        return static_cast<std::uint16_t>(30720 - std::lround(note * 256));
    };
    CHECK(cell_of(song, 0, 0, 1) == NoteEvent{NoteEvent::set_pitch, 0, 2, 0, 3, pitch(50.5)});
    CHECK(cell_of(song, 0, 0, 2) == NoteEvent{NoteEvent::set_pitch, 0, 2, 0, 3, pitch(51)});
    CHECK(cell_of(song, 0, 0, 3) == NoteEvent{}); // It is there already.
}

TEST_CASE("slides of a MOD song change the period") {
    auto file = small_xm(4, 64, {{49, 1, 0, 0, 0}});
    file.patterns[0].cells.resize(16);
    file.patterns[0].cells[4] = {0, 0, 0, 1, 10}; // From 428 to 378, for a finetune of 0.
    file.patterns[0].cells[8] = {0, 0, 0, 1, 0};  // ProTracker doesn't remember it.
    const auto song = import(write_mod(file));
    const auto cell = cell_of(song, 0, 0, 1);
    CHECK(cell.note == NoteEvent::set_pitch);
    CHECK(cell.effect == 3);
    const double tuning = -16 / 128.0;
    const double period = 428 * std::exp2(-tuning / 12);
    CHECK(30720 - cell.value == std::lround((48 + 12 * std::log2(period / (period - 50))) * 256));
    CHECK(cell_of(song, 0, 0, 2) == NoteEvent{});
}

TEST_CASE("channels of a MOD song go to the sides") {
    const auto song =
        import(write_mod(small_xm(4, 64, {{49, 1, 0, 0, 0}, {49, 1, 0, 0, 0}, {}, {}})));
    // The sample's own volume is 48.
    CHECK(cell_of(song, 0, 0, 0) == NoteEvent{49, 97, 2, 2, 0, 0x2000});
    CHECK(cell_of(song, 0, 1, 0) == NoteEvent{49, 97, 2, 2, 0, 0x6000});
}

TEST_CASE("several effects of a cell get tracks of their own") {
    const auto song = import(small_xm(2, 4,
                                      {{49, 1, 0, 0, 0},
                                       {49, 1, 0, 0, 0},
                                       {0, 0, 0xB4, 0xA, 0x02}, // Vibrato, and down.
                                       {0, 0, 0, 0, 0}}));
    // Two for the first channel, one for the second, and one for the song.
    REQUIRE(tracks_of(song) == 4);
    CHECK(cell_of(song, 0, 0, 1) == NoteEvent{0, 0, 0, 0, 0x0A, 8});
    CHECK(cell_of(song, 0, 1, 1) == NoteEvent{NoteEvent::previous_track, 0, 0, 0, 4, 32});
    CHECK(cell_of(song, 0, 2, 0).note == 49);
    CHECK(cell_of(song, 0, 3, 0) == NoteEvent{0, 0, 0, 0, 0x34, 0x0200});
    // The vibrato is over.
    CHECK(cell_of(song, 0, 0, 2) == NoteEvent{NoteEvent::set_pitch, 0, 2, 0, 3, 30720 - 48 * 256});
}

TEST_CASE("a new note silences one with an envelope") {
    const auto song = import(small_xm(1, 4, {{49, 2, 0, 0, 0}, {}, {52, 2, 0, 0, 0}}));
    REQUIRE(tracks_of(song) == 2);
    CHECK(cell_of(song, 0, 0, 2) == NoteEvent{NoteEvent::note_off, 1, 0, 0, 0, 0});
    CHECK(cell_of(song, 0, 1, 2) == NoteEvent{52, 65, 3, 0, 0, 0});
}

TEST_CASE("delayed notes keep their panning") {
    const auto song = import(
        small_xm(1, 4, {{49, 1, 0, 0xE, 0xD3}, {49, 1, 0xC0, 0xE, 0xD3}, {49, 1, 0, 0xE, 0xD6}}));
    CHECK(cell_of(song, 0, 0, 0) == NoteEvent{49, 0, 2, 0, 0x1D, 3});
    CHECK(cell_of(song, 0, 0, 1) == NoteEvent{49, 0, 2, 2, 0x50, 0});
    CHECK(cell_of(song, 0, 0, 2) == NoteEvent{}); // Too late for its row.
}

TEST_CASE("the global volume of an XM song is an amplifier") {
    const auto song = import(small_xm(1, 4, {{49, 1, 0, 0x10, 32}, {0, 0, 0, 0x11, 0x01}}));
    REQUIRE(song.modules.size() == 4);
    CHECK(song.modules[3]->type == "Amplifier");
    CHECK(core::connected(song, 1, 3));
    CHECK(core::connected(song, 3, 0));
    CHECK_FALSE(core::connected(song, 1, 0));
    CHECK(cell_of(song, 0, 1, 0) == NoteEvent{0, 0, 4, 1, 0, 32 * 128});
    CHECK(cell_of(song, 0, 1, 1) == NoteEvent{0, 0, 4, 1, 0, 27 * 128});
}

TEST_CASE("effects of XM songs that are left out are reported") {
    static_cast<void>(import(
        small_xm(1, 4, {{49, 1, 0, 7, 0x44}, {0, 0, 0, 0x1D, 0x11}, {0, 0, 0, 0x15, 4}}), 3));
}

TEST_CASE("an imported XM song sounds as it should") {
    // Volumes from 64 to 32, down by 20 in a row, cut, back again, and an octave higher.
    const auto song = import(small_xm(1, 8,
                                      {{49, 1, 0, 0, 0},
                                       {0, 0, 0x30, 0, 0},
                                       {0, 0, 0, 0xA, 0x04},
                                       {},
                                       {0, 0, 0, 0xC, 0},
                                       {61, 1, 0, 0, 0},
                                       {0, 0, 0, 2, 0x26}, // 38/16 for 5 ticks: 11.875 semitones.
                                       {}}));
    const auto sound = render(song, 8);
    const float full = sound.peak(0);
    CHECK(full > 0.05F);
    CHECK(sound.peak(1) == doctest::Approx(full / 2).epsilon(0.02));
    CHECK(sound.peak(3) == doctest::Approx(full * 12 / 64).epsilon(0.02));
    CHECK(sound.peak(4) < full / 100);
    // 8363 Hz are 261 waves of 32 frames in a second, and a line is 0.12 seconds.
    CHECK(std::abs(sound.waves(0) - 31) <= 1);
    CHECK(std::abs(sound.waves(5) - 63) <= 1);
    CHECK(std::abs(sound.waves(7) - 31) <= 1);
}

TEST_CASE("a note of an XM song sounds on in the next pattern") {
    auto file = small_xm(1, 2, {{49, 1, 0, 0, 0}});
    file.orders = {0, 1};
    file.patterns.push_back({2, {}});
    const auto sound = render(import(file), 4);
    CHECK(sound.peak(3) == doctest::Approx(sound.peak(0)).epsilon(0.02));
}

TEST_CASE("large and strange XM songs stay within the limits") {
    formats::XmSong song;
    CHECK_FALSE(editor::song_from_xm(song).value);
    song.orders = {7}; // There are no patterns.
    const auto empty = editor::song_from_xm(song);
    REQUIRE(empty.value);
    CHECK(empty.value->pattern_for_slot(0)->lines == 64);

    // Every channel has a loop within that of the one before, so it would take for ever.
    song = small_xm(128, 256, std::vector<XmCell>(std::size_t{128} * 256, {49, 1, 0, 0xE, 0x6F}));
    song.instruments = formats::read_xm(write_xm(small_xm(1, 1, {}))).value->instruments;
    const auto endless = editor::song_from_xm(song);
    REQUIRE(endless.value);
    CHECK_FALSE(endless.issues.empty());
    CHECK(tracks_of(*endless.value) <= core::EditLimits::tracks);

    // More effects than there are tracks for.
    song = small_xm(128, 2, std::vector<XmCell>(256, {49, 2, 0xB4, 0xA, 0x02}));
    song.instruments = formats::read_xm(write_xm(small_xm(1, 1, {}))).value->instruments;
    const auto wide = editor::song_from_xm(song);
    REQUIRE(wide.value);
    CHECK_FALSE(wide.issues.empty());
    CHECK(tracks_of(*wide.value) <= core::EditLimits::tracks);
}
