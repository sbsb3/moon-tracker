#include "formats/sunvox_import.h"
#include "tests/sunvox_builder.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <random>
#include <span>
#include <string>
#include <variant>

using namespace tracker;
using formats::import_sunsynth;
using formats::import_sunvox;
using formats::ImportIssue;
using formats::IssueKind;
using tests::SunvoxBuilder;

namespace {

const ImportIssue* find_issue(const std::vector<ImportIssue>& issues, IssueKind kind,
                              std::string_view text) {
    const auto found = std::ranges::find_if(issues, [&](const ImportIssue& issue) {
        return issue.kind == kind && issue.message.find(text) != std::string::npos;
    });
    return found == issues.end() ? nullptr : &*found;
}

/// A song with a valid output module, plus whatever the test adds.
SunvoxBuilder song_start() {
    SunvoxBuilder b;
    b.chunk("SVOX").values("SFFF", {0x43}).chunk("SEND");
    return b;
}

} // namespace

TEST_CASE("a small song imports completely") {
    const auto result = import_sunvox(tests::small_song());
    REQUIRE(result.value);
    CHECK(result.issues.empty());
    const auto& song = *result.value;
    CHECK(song.name == "Test song");
    CHECK(song.version == 0x02010400);
    CHECK(song.base_version == 0x01090000);
    CHECK(song.bpm == 140);
    CHECK(song.restart_line == 16);
    CHECK(song.ticks_per_line == 3);
    CHECK(song.global_volume == 90);
    CHECK(song.has_supertracks());
    CHECK(song.grid_beat == 4);
    CHECK(song.sync == 0x15);
    CHECK(song.foreign.empty());

    REQUIRE(song.patterns.size() == 3);
    const auto* pattern = std::get_if<core::Pattern>(&song.patterns[0].content);
    REQUIRE(pattern);
    CHECK(pattern->name == "Intro");
    CHECK(pattern->tracks == 2);
    CHECK(pattern->lines == 2);
    CHECK(pattern->event_at(0, 0) == core::NoteEvent{61, 129, 3, 2, 1, 0x1234});
    CHECK(pattern->event_at(1, 1).note == core::NoteEvent::note_off);
    CHECK(pattern->event_at(2, 0) == core::NoteEvent{});
    CHECK(pattern->event_at(0, 2) == core::NoteEvent{});
    CHECK(pattern->foreground == core::Color{1, 2, 3});
    CHECK(pattern->background == core::Color{4, 5, 6});
    CHECK(pattern->icon);
    CHECK(song.patterns[0].x == -4);
    CHECK(song.patterns[0].y == 8);
    CHECK(song.patterns[1].empty());
    CHECK(song.pattern_for_slot(1) == nullptr);
    CHECK(song.pattern_for_slot(2) == pattern);
    CHECK(song.patterns[2].x == 16);
    CHECK(song.pattern_for_slot(3) == nullptr);

    REQUIRE(song.modules.size() == 3);
    CHECK(song.modules[0]->inputs == std::vector<std::int32_t>{2, -1});
    CHECK_FALSE(song.modules[1]);
    const auto& lead = *song.modules[2];
    CHECK(lead.name == "Lead");
    CHECK(lead.type == "Generator");
    CHECK(lead.finetune == -20);
    CHECK(lead.relative_note == 12);
    CHECK(lead.x == 100);
    CHECK(lead.y == -200);
    CHECK(lead.layer == 1);
    CHECK(lead.scale == 300);
    CHECK(lead.color == core::Color{7, 8, 9});
    CHECK(lead.controllers == std::vector<std::int32_t>{128, -1});
    CHECK(lead.foreign.empty());
    CHECK((lead.midi_notes == core::MidiNotes{}));
    REQUIRE(lead.data.size() == 1);
    CHECK(lead.data[0].index == 1);
    CHECK(lead.data[0].bytes.size() == 3);
    CHECK(lead.data[0].flags == 1U);
    CHECK(lead.data[0].sample_rate == 22050U);
}

TEST_CASE("the MIDI controllers assigned to a module's controllers are read") {
    using Bytes = std::vector<std::uint8_t>;
    const auto read = [](const Bytes& bytes) {
        SunvoxBuilder b;
        b.chunk("SVOX").values("SFFF", {1}).text("STYP", "Generator");
        b.header("CMID", static_cast<std::uint32_t>(bytes.size()));
        const auto as_bytes = std::as_bytes(std::span(bytes));
        auto file = b.file();
        file.insert(file.end(), as_bytes.begin(), as_bytes.end());
        const auto end = SunvoxBuilder().chunk("SEND").file();
        file.insert(file.end(), end.begin(), end.end());
        auto result = import_sunvox(file);
        REQUIRE(result.value);
        REQUIRE(result.value->modules.size() == 1);
        return std::pair(*result.value->modules[0], result.issues.size());
    };
    // Unset, controller 16 on all channels, unset with odd values, and 27 on channel 16 from the
    // middle down to the beginning.
    const auto [module, issues] = read({0, 0, 0, 0, 0, 0, 0,    0xFF, 3, 0,  0, 0, 16, 0, 0,   200,
                                        0, 0, 0, 0, 0, 0, 0x10, 0x38, 3, 16, 0, 0, 27, 0, 100, 0});
    const std::vector<core::MidiControl> expected{{2, 0, 16, 0, 0x8000}, {4, 16, 27, 0x4000, 0}};
    CHECK((module.midi_controls == expected));
    CHECK(module.foreign.empty());
    CHECK(issues == 0);
    // The end can't be beyond the whole range.
    CHECK(read({3, 0, 0, 0, 1, 0, 0, 0xFF}).first.midi_controls.at(0).last == 0x8000);

    // Everything else is kept and reported once, and what is known still works.
    for (const Bytes& other : {Bytes{1, 0, 0, 0, 60, 0, 0, 200},    // A note.
                               Bytes{3, 0, 5, 0, 16, 0, 0, 200},    // Another curve.
                               Bytes{3, 17, 0, 0, 16, 0, 0, 200},   // No such channel.
                               Bytes{3, 0, 0, 0, 120, 0, 0, 200},   // A command.
                               Bytes{3, 0, 0, 0, 16, 1, 0, 200}}) { // Number 272.
        auto bytes = other;
        bytes.insert(bytes.end(), other.begin(), other.end());
        for (const std::uint8_t byte : Bytes{3, 0, 0, 0, 7, 0, 0, 200}) {
            bytes.push_back(byte);
        }
        const auto [kept, reports] = read(bytes);
        REQUIRE(kept.midi_controls.size() == 1);
        CHECK(kept.midi_controls[0].controller == 3);
        CHECK(kept.foreign.size() == 1);
        CHECK(reports == 1);
    }

    // Damage, and more records than controllers can have numbers.
    const auto [damaged, reports] = read(Bytes(9, 3));
    CHECK(damaged.midi_controls.empty());
    CHECK(damaged.foreign.size() == 1);
    CHECK(reports == 1);
    Bytes many;
    for (int i = 0; i < 300; ++i) {
        for (const std::uint8_t byte : Bytes{3, 0, 0, 0, 7, 0, 0, 200}) {
            many.push_back(byte);
        }
    }
    CHECK(read(many).first.midi_controls.size() == 255);
}

TEST_CASE("the MIDI notes that a module plays are read") {
    using When = core::MidiNotes::When;
    struct Case {
        std::int32_t flags;
        core::MidiNotes notes;
        std::size_t kept;
    };
    for (const auto& [flags, notes, kept] : {
             Case{0, {}, 0},
             Case{1, {When::always, 0}, 0},
             Case{1 | 16 << 1, {When::always, 16}, 0},
             Case{3 << 1, {When::selected, 3}, 0},
             Case{0x40, {When::never, 0}, 0},
             Case{1 | 17 << 1, {}, 1}, // There is no channel 17.
             Case{0x81, {When::always, 0}, 1},
         }) {
        CAPTURE(flags);
        SunvoxBuilder b;
        b.chunk("SVOX").values("SFFF", {1}).text("STYP", "Generator").values("SMII", {flags});
        b.chunk("SEND");
        const auto result = import_sunvox(b.file());
        REQUIRE(result.value);
        REQUIRE(result.value->modules.size() == 1);
        CHECK((result.value->modules[0]->midi_notes == notes));
        CHECK(result.value->modules[0]->foreign.size() == kept);
    }
}

TEST_CASE("the picture that a module shows of its sound is read") {
    using Picture = core::ModulePicture;
    const auto read = [](const std::vector<std::int32_t>& values) {
        SunvoxBuilder b;
        b.chunk("SVOX").values("SFFF", {1}).text("STYP", "Generator");
        for (const auto value : values) {
            b.values("SVPR", {value});
        }
        auto result = import_sunvox(b.chunk("SEND").file());
        REQUIRE(result.value);
        REQUIRE(result.value->modules.size() == 1);
        CHECK(result.value->modules[0]->foreign.size() == values.size()); // It says more.
        return result.value->modules[0]->picture;
    };
    CHECK_FALSE(read({}).has_value());
    CHECK_FALSE(read({0x000C0101}).has_value()); // What a new module has.
    CHECK(read({0x000C0001}) == Picture::none);
    CHECK(read({0x100C22C2}) == Picture::oscilloscope); // With other bits around the mode.
    CHECK(read({0x000C0301}) == Picture::bars);
    CHECK(read({0x000C0401}) == Picture::mirrored_bars);
    CHECK(read({0x000C0501}) == Picture::stereo);
    CHECK(read({0x000C0601}) == Picture::stereo);
    CHECK_FALSE(read({0x000C0701}).has_value());
    CHECK_FALSE(read({-1}).has_value());

    SunvoxBuilder b;
    b.chunk("SVOX").values("SFFF", {1}).text("STYP", "Generator").bytes("SVPR", {1, 3});
    const auto damaged = import_sunvox(b.chunk("SEND").file());
    REQUIRE(damaged.value);
    CHECK_FALSE(damaged.value->modules[0]->picture.has_value());
    CHECK(damaged.value->modules[0]->foreign.size() == 1);
}

TEST_CASE("the MIDI device that a module plays is read") {
    const auto read = [](const char* id, std::int32_t value) {
        SunvoxBuilder b;
        b.chunk("SVOX").values("SFFF", {1}).text("STYP", "Generator").text("SMIN", "Synth 1");
        b.values(id, {value}).chunk("SEND");
        auto result = import_sunvox(b.file());
        REQUIRE(result.value);
        REQUIRE(result.value->modules.size() == 1);
        return *result.value->modules[0];
    };
    CHECK((read("SMIC", 0).midi_output == core::MidiOutput{"Synth 1", 1, -1, -1}));
    CHECK((read("SMIC", 16).midi_output == core::MidiOutput{"Synth 1", 16, -1, -1}));
    CHECK((read("SMIB", 16383).midi_output == core::MidiOutput{"Synth 1", 1, 16383, -1}));
    CHECK((read("SMIP", 127).midi_output == core::MidiOutput{"Synth 1", 1, -1, 127}));
    CHECK(read("SMIP", -1).foreign.empty());
    for (const auto& [id, value] :
         {std::pair{"SMIC", 17}, std::pair{"SMIC", -1}, std::pair{"SMIC", 257},
          std::pair{"SMIB", 16384}, std::pair{"SMIB", 0x10000}, std::pair{"SMIP", 128},
          std::pair{"SMIP", -2}}) {
        CAPTURE(id);
        CAPTURE(value);
        const auto module = read(id, value);
        CHECK((module.midi_output == core::MidiOutput{"Synth 1", 1, -1, -1}));
        CHECK(module.foreign.size() == 1);
    }
}

TEST_CASE("the places of links are read") {
    SunvoxBuilder b;
    b.chunk("SVOX");
    b.values("SFFF", {0x43}).values("SLNK", {1, -1, 1}).values("SLnK", {2, -1, 0}).chunk("SEND");
    b.values("SFFF", {0x49}).text("STYP", "MultiSynth").chunk("SEND");
    const auto result = import_sunvox(b.file());
    REQUIRE(result.value);
    CHECK(result.issues.empty());
    CHECK(result.value->modules[0]->input_ports == std::vector<std::int32_t>{2, -1, 0});
    CHECK(result.value->modules[0]->foreign.empty());
}

TEST_CASE("unknown flags of a song are kept and reported") {
    auto b = song_start();
    const auto result = import_sunvox(b.values("FLGS", {5}).file());
    REQUIRE(result.value);
    CHECK(result.value->flags == 5);
    CHECK(find_issue(result.issues, IssueKind::unknown, "project flags 4"));
}

TEST_CASE("a module file imports completely") {
    const auto file = tests::small_module();
    CHECK(formats::detect_sunvox_file(file) == formats::SunvoxFileType::module);
    const auto result = import_sunsynth(file);
    REQUIRE(result.value);
    CHECK(result.issues.empty());
    CHECK(result.value->version == 1);
    CHECK(result.value->module.type == "Echo");
    CHECK(result.value->module.controllers.size() == 2);
}

TEST_CASE("other files are rejected") {
    CHECK_FALSE(import_sunvox({}).value);
    CHECK_FALSE(import_sunvox(tests::small_module()).value);
    CHECK_FALSE(import_sunsynth(tests::small_song()).value);
    // A .sunpat file has data in its first chunk.
    CHECK_FALSE(import_sunvox(SunvoxBuilder().values("SVOX", {1, 1}).file()).value);
    CHECK_FALSE(import_sunsynth(SunvoxBuilder().chunk("SSYN").file()).value);
    CHECK_FALSE(import_sunsynth(SunvoxBuilder().chunk("SSYN").chunk("SEND").file()).value);
}

TEST_CASE("module numbers use two bytes") {
    auto b = song_start();
    b.bytes("PDTA", {1, 0, 0x2C, 0x01, 0, 0, 0, 0}).values("PCHN", {1}).values("PLIN", {1});
    b.chunk("PEND");
    const auto result = import_sunvox(b.file());
    REQUIRE(result.value);
    CHECK(result.value->pattern_for_slot(0)->event_at(0, 0).module == 300);
    CHECK(find_issue(result.issues, IssueKind::damaged, "missing module 299"));
}

TEST_CASE("unknown chunks are kept with their owner and reported") {
    SunvoxBuilder b;
    b.chunk("SVOX").bytes("X\x1B"
                          "1 ",
                          {1});
    b.values("PXXX", {0}).values("PCHN", {0}).bytes("XPAT", {2}).chunk("PEND");
    b.values("SFFF", {0x43}).bytes("XMOD", {3}).bytes("XMOD", {4}).chunk("SEND");
    const auto result = import_sunvox(b.file());
    REQUIRE(result.value);
    CHECK(result.value->foreign.size() == 1);
    CHECK(result.value->patterns[0].foreign.size() == 1);
    REQUIRE(result.value->modules[0]->foreign.size() == 2);
    CHECK(result.value->modules[0]->foreign[1].data[0] == std::byte{4});
    CHECK(find_issue(result.issues, IssueKind::unknown, "X\\x1B1 "));
    const auto* repeated = find_issue(result.issues, IssueKind::unknown, "XMOD");
    REQUIRE(repeated);
    CHECK(repeated->count == 2);
}

TEST_CASE("features beyond the planned engine are reported") {
    auto b = song_start();
    b.values("SFFF", {0x49}).text("STYP", "GPIO").bytes("CHDT", {1}).chunk("SEND");
    b.bytes("PDTA", {131, 0, 0, 0, 0x33, 0, 0, 0, 0, 0, 0, 0, 0x33, 0, 0, 0});
    b.values("PCHN", {2}).values("PLIN", {1}).chunk("PEND");
    const auto result = import_sunvox(b.file());
    REQUIRE(result.value);
    CHECK(find_issue(result.issues, IssueKind::unsupported, "GPIO"));
    CHECK(find_issue(result.issues, IssueKind::unsupported, "note command 131"));
    const auto* effect = find_issue(result.issues, IssueKind::unsupported, "effect 33");
    REQUIRE(effect);
    CHECK(effect->count == 2);
    // Data without a number has no place in the model, but isn't lost.
    CHECK(result.value->modules[1]->foreign.size() == 1);
}

TEST_CASE("pattern data that doesn't fit the declared size") {
    const auto import_pattern = [](std::int32_t tracks, std::int32_t lines) {
        auto b = song_start();
        b.bytes("PDTA", {5, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0, 0, 0, 0, 0, 0, 7});
        b.values("PCHN", {tracks}).values("PLIN", {lines}).chunk("PEND");
        auto result = import_sunvox(b.file());
        REQUIRE(result.value);
        CHECK(result.issues.size() == 1);
        return std::move(result.value->patterns.at(0));
    };
    SUBCASE("too short") {
        const auto slot = import_pattern(2, 1000);
        const auto& pattern = std::get<core::Pattern>(slot.content);
        CHECK(pattern.lines == 1000);
        CHECK(pattern.events.size() == 2);
        CHECK(pattern.event_at(1, 0).note == 6);
        CHECK(pattern.event_at(1, 999) == core::NoteEvent{});
    }
    SUBCASE("too long") {
        const auto slot = import_pattern(1, 1);
        CHECK(std::get<core::Pattern>(slot.content).events.size() == 1);
        CHECK(slot.foreign.size() == 1);
    }
    SUBCASE("zero, negative or huge sizes") {
        constexpr std::array<std::array<std::int32_t, 2>, 4> sizes{
            {{0, 4}, {4, 0}, {-1, -1}, {2, 2000000000}}};
        for (const auto& [tracks, lines] : sizes) {
            const auto slot = import_pattern(tracks, lines);
            CHECK(std::get<core::Pattern>(slot.content).lines == 0);
            CHECK(slot.foreign.size() == 1);
        }
    }
}

TEST_CASE("bad references are reported and lead nowhere") {
    SunvoxBuilder b;
    b.chunk("SVOX").values("SFFF", {0x43}).values("SLNK", {-1, 7, -5}).chunk("SEND");
    b.values("PPAR", {1}).chunk("PEND"); // A cycle of two clones.
    b.values("PPAR", {0}).chunk("PEND");
    b.values("PPAR", {2147483647}).chunk("PEND");
    const auto result = import_sunvox(b.file());
    REQUIRE(result.value);
    CHECK(find_issue(result.issues, IssueKind::damaged, "missing module 7"));
    CHECK(find_issue(result.issues, IssueKind::damaged, "missing module -5"));
    CHECK_FALSE(find_issue(result.issues, IssueKind::damaged, "missing module -1"));
    for (std::size_t slot = 0; slot < 3; ++slot) {
        CHECK(result.value->pattern_for_slot(slot) == nullptr);
    }
    CHECK(find_issue(result.issues, IssueKind::damaged, "pattern 2 clones"));
}

TEST_CASE("values of the wrong size keep the default and the data") {
    auto b = song_start();
    b.bytes("BPM ", {1, 2}).values("SPED", {0}).values("SFFF", {1}).text("STYP", "Echo");
    b.bytes("CVAL", {1}).values("CVAL", {9}).chunk("SEND");
    const auto result = import_sunvox(b.file());
    REQUIRE(result.value);
    CHECK(result.value->bpm == 125);
    CHECK(result.value->ticks_per_line == 6);
    CHECK(result.value->foreign.size() == 2);
    // The second controller stays the second.
    CHECK(result.value->modules[1]->controllers == std::vector<std::int32_t>{0, 9});
}

TEST_CASE("limits on slots and issues") {
    auto b = song_start();
    SUBCASE("slots") {
        for (std::size_t i = 0; i <= formats::SunvoxLimits::slots; ++i) {
            b.chunk("PEND");
        }
        const auto result = import_sunvox(b.file());
        CHECK_FALSE(result.value);
        CHECK_FALSE(result.error.empty());
    }
    SUBCASE("issues") {
        for (int i = 0; i < 2000; ++i) {
            b.values("PPAR", {-2 - i}).chunk("PEND");
        }
        b.values("SFFF", {1}).text("STYP", "Echo").header("SLNK", 8000);
        auto file = b.file();
        for (std::uint32_t i = 100; i < 2100; ++i) {
            file.push_back(static_cast<std::byte>(i & 0xFFU));
            file.push_back(static_cast<std::byte>(i >> 8U));
            file.push_back(std::byte{0});
            file.push_back(std::byte{0});
        }
        const auto result = import_sunvox(file);
        REQUIRE(result.value);
        CHECK(result.issues.size() == formats::IssueList::max_issues + 1);
    }
}

TEST_CASE("every truncation keeps what came before") {
    const auto file = tests::small_song();
    for (std::size_t size = 0; size < file.size(); ++size) {
        const auto result = import_sunvox(std::span(file).first(size));
        CHECK(result.value.has_value() == (size >= 8));
        // Every cut loses at least the last module's end.
        CHECK((!result.value || !result.issues.empty()));
    }
    const auto module = tests::small_module();
    for (std::size_t size = 0; size < module.size(); ++size) {
        const auto result = import_sunsynth(std::span(module).first(size));
        CHECK((!result.value || !result.issues.empty()));
    }
}

TEST_CASE("random damage is survived") {
    // A quick check for every compiler and sanitizer; the fuzz target goes further.
    std::minstd_rand random(1);
    const auto song = tests::small_song();
    const auto module = tests::small_module();
    for (int round = 0; round < 20000; ++round) {
        auto file = round % 4 == 0 ? module : song;
        for (auto edits = random() % 6 + 1; edits > 0; --edits) {
            file[random() % file.size()] = static_cast<std::byte>(random() % 256);
        }
        const auto as_song = import_sunvox(file);
        CHECK(as_song.value.has_value() == as_song.error.empty());
        const auto as_module = import_sunsynth(file);
        CHECK(as_module.value.has_value() == as_module.error.empty());
    }
}

TEST_CASE("text from files is made printable") {
    CHECK(formats::printable("Caf\xC3\xA9") == "Caf\xC3\xA9");
    CHECK(formats::printable("a\x1B[2J\n") == "a\\x1B[2J\\x0A");
    CHECK(formats::printable("\xC2\x9B"
                             "1m") == "\\xC2\\x9B1m");
    CHECK(formats::printable("\x9B"
                             "1m") == "\\x9B1m");
}
