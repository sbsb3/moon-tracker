#include "engine/engine.h"
#include "formats/file_io.h"
#include "formats/project_file.h"
#include "formats/sunvox_import.h"
#include "formats/zip.h"
#include "tests/playback_songs.h"
#include "tests/project_example.h"
#include "tests/sunvox_builder.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <ostream> // doctest prints strings with it.
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace tracker;
using formats::IssueKind;
using formats::read_project;
using formats::write_project;

namespace {

const std::filesystem::path data_folder = TRACKER_TEST_DATA;

std::span<const std::byte> bytes_of(std::string_view text) {
    return std::as_bytes(std::span(text));
}

/// A project file with this JSON and nothing else.
std::vector<std::byte> with_json(std::string_view json) {
    formats::ZipWriter zip;
    zip.add("project.json", bytes_of(json));
    return zip.finish();
}

/// A project file with an output module and these extra members.
std::vector<std::byte> with_members(const std::string& members) {
    return with_json(R"({"format": "tracker-project", "version": 1, )" + members + "}");
}

bool has_issue(const std::vector<formats::ImportIssue>& issues, IssueKind kind,
               std::string_view text) {
    return std::ranges::any_of(issues, [&](const auto& issue) {
        return issue.kind == kind && issue.message.find(text) != std::string::npos;
    });
}

std::vector<float> render(const core::Project& project) {
    engine::Engine engine(std::make_shared<const core::Project>(project), {});
    std::vector<float> left(30000);
    std::vector<float> right(30000);
    engine.start();
    engine.render(left, right);
    left.insert(left.end(), right.begin(), right.end());
    return left;
}

} // namespace

TEST_CASE("a project survives saving and loading") {
    const auto project = tests::project_v1();
    const auto file = write_project(project);
    REQUIRE(file.error == "");
    CHECK(formats::is_project_file(file.bytes));
    const auto result = read_project(file.bytes);
    REQUIRE(result.value);
    CHECK((*result.value == project));
    CHECK(has_issue(result.issues, IssueKind::unknown, "member 'future'"));
    CHECK(has_issue(result.issues, IssueKind::unknown, "file 'notes.txt'"));
    CHECK(has_issue(result.issues, IssueKind::unsupported, "module type"));

    // The same project always gives the same file.
    CHECK((write_project(*result.value).bytes == file.bytes));
}

TEST_CASE("an empty project survives saving and loading") {
    const auto file = write_project({});
    REQUIRE(file.error == "");
    const auto result = read_project(file.bytes);
    REQUIRE(result.value);
    CHECK((*result.value == core::Project{}));
}

TEST_CASE("imported songs survive saving and loading") {
    for (const auto& song : tests::all_songs()) {
        CAPTURE(song.name);
        const auto imported = formats::import_sunvox(tests::write_sunvox(song.project));
        REQUIRE(imported.value);
        const auto file = write_project(*imported.value);
        REQUIRE(file.error == "");
        const auto result = formats::read_song(file.bytes);
        REQUIRE(result.value);
        // Some songs have issues on purpose. A slot without a pattern is only one in SunVox files.
        CHECK(result.issues.size() <= imported.issues.size());
        CHECK((*result.value == *imported.value));
        // The random songs would add little here.
        if (!std::ranges::any_of(song.name, [](char c) { return c >= '1' && c <= '9'; })) {
            CHECK((render(*result.value) == render(*imported.value)));
        }
    }
    const auto small = formats::read_song(tests::small_song());
    REQUIRE(small.value);
    CHECK(write_project(*small.value).error == "");
}

// To add a file for a new version, run the tests with --no-skip -tc="write the example*". Don't
// replace a file of a version that people have used.
TEST_CASE("write the example of the current version" * doctest::skip()) {
    const auto file = write_project(tests::project_v1());
    REQUIRE(file.error == "");
    CHECK(formats::replace_file(data_folder / "project-v1.tracker", file.bytes) == "");
}

TEST_CASE("a MIDI output that isn't valid keeps its defaults") {
    const auto result = read_project(with_members(R"("modules": [{"type": "FM", "midi_out": "A",
            "midi_out_channel": 0, "midi_out_bank": 16384, "midi_out_program": -2}])"));
    REQUIRE(result.value);
    CHECK((result.value->modules[0]->midi_output == core::MidiOutput{"A", 1, -1, -1}));
    CHECK(has_issue(result.issues, IssueKind::damaged, "bad value of 'midi_out_channel'"));
    CHECK(has_issue(result.issues, IssueKind::damaged, "bad value of 'midi_out_bank'"));
    CHECK(has_issue(result.issues, IssueKind::damaged, "bad value of 'midi_out_program'"));
}

TEST_CASE("files of every format version still open") {
    // The second file has the same contents, compressed by another program.
    for (const char* name : {"project-v1.tracker", "project-v1-deflated.tracker"}) {
        CAPTURE(name);
        const auto file = formats::read_file(data_folder / name);
        REQUIRE(file.error == "");
        const auto result = read_project(file.bytes);
        REQUIRE(result.value);
        CHECK_FALSE(has_issue(result.issues, IssueKind::damaged, "file"));
        CHECK((*result.value == tests::project_v1()));
    }
}

TEST_CASE("the written format changes only together with its version") {
    static_assert(formats::project_format_version == 1);
    const auto file = formats::read_file(data_folder / "project-v1.tracker");
    CHECK((write_project(tests::project_v1()).bytes == file.bytes));
}

TEST_CASE("files that aren't projects are rejected") {
    CHECK_FALSE(read_project({}).value);
    CHECK_FALSE(read_project(tests::small_song()).value);
    CHECK_FALSE(read_project(formats::ZipWriter().finish()).value);
    CHECK_FALSE(read_project(with_json("")).value);
    CHECK_FALSE(read_project(with_json("[]")).value);
    CHECK_FALSE(read_project(with_json("{}")).value);
    CHECK_FALSE(read_project(with_json(R"({"format": "other", "version": 1})")).value);
    CHECK_FALSE(read_project(with_json(R"({"format": "tracker-project"})")).value);
    CHECK_FALSE(read_project(with_json(R"({"format": "tracker-project", "version": 0})")).value);
    const auto newer =
        read_project(with_json(R"({"format": "tracker-project", "version": 2, "bpm": []})"));
    CHECK_FALSE(newer.value);
    CHECK(newer.error.find("newer version") != std::string::npos);
}

TEST_CASE("bad values are reported and replaced") {
    const auto result = read_project(with_members(R"(
        "bpm": 0, "ticks_per_line": 1.5, "global_volume": -1, "name": 7,
        "modules": [{"flags": 2, "color": "red", "inputs": [4294967296, 9], "x": "1"}, 3,
                    {"type": "Echo", "future": 1, "data": [{"index": 1, "file": "gone.bin"},
                                                           {"hex": "0g"}, {"hex": "00", "z": 1}]}],
        "patterns": [{"clone_of": 1}, {"clone_of": -5},
                     {"pattern": {"tracks": 2, "lines": 2, "stored_events": 5, "icon": "00",
                                  "events": ["0 0 1 0 0 0 0 0", "0 0 2 0 0 0 0 0", 1, "",
                                             "0 2 1 0 0 0 0 0", "2 0 1 0 0 0 0 0",
                                             "1 1 256 0 0 0 0 0", "1 1 1 0 0 0 0 0 ",
                                             "1 1 1 0 0 0 0", "1 0 3 0 0 0 0 0"]}},
                     {"pattern": {"tracks": 1025, "lines": 1}}, false],
        "sunvox_chunks": [{"id": "ABC", "hex": ""}, {"id": "ABCD", "hex": "01"}])"));
    REQUIRE(result.value);
    const auto& project = *result.value;
    CHECK(project.bpm == 125);
    CHECK(project.ticks_per_line == 6);
    CHECK(project.global_volume == 80);
    CHECK(project.name.empty());
    REQUIRE(project.modules.size() == 3);
    CHECK_FALSE(project.modules[0]->color);
    CHECK(project.modules[0]->inputs == std::vector<std::int32_t>{0, 9});
    CHECK(project.modules[1]);
    REQUIRE(project.modules[2]->data.size() == 3);
    CHECK(project.modules[2]->data[2].bytes.size() == 1);
    CHECK(project.modules[2]->foreign_members.size() == 1);
    REQUIRE(project.patterns.size() == 5);
    const auto* pattern = project.pattern_for_slot(2);
    REQUIRE(pattern);
    CHECK(pattern->events.size() == 4);
    CHECK(pattern->event_at(0, 0).note == 1);
    CHECK(pattern->event_at(0, 1).note == 3);
    CHECK(pattern->event_at(1, 1).note == 0);
    CHECK_FALSE(pattern->icon);
    CHECK(project.pattern_for_slot(3)->tracks == 0);
    REQUIRE(project.foreign.size() == 1);

    for (const char* text : {"'bpm'",
                             "'ticks_per_line'",
                             "'global_volume'",
                             "'name'",
                             "'color'",
                             "'inputs'",
                             "'x'",
                             "module 1 isn't an object",
                             "missing file 'gone.bin'",
                             "'hex'",
                             "'z' is left out",
                             "'stored_events'",
                             "'icon'",
                             "'events'",
                             "'tracks'",
                             "pattern 4 isn't an object",
                             "'id'",
                             "link from missing module 9",
                             "pattern 0 clones slot 1",
                             "pattern 1 clones slot -5"}) {
        CAPTURE(text);
        CHECK(has_issue(result.issues, IssueKind::damaged, text));
    }
    // What was read can be saved.
    CHECK(write_project(project).error == "");
}

TEST_CASE("a file belongs to one block of data") {
    formats::ZipWriter zip;
    zip.add("project.json", bytes_of(R"({"format": "tracker-project", "version": 1, "sunvox_chunks":
                        [{"id": "AAAA", "file": "a"}, {"id": "BBBB", "file": "a"}]})"));
    zip.add("a", bytes_of("abc"));
    zip.add("../b", bytes_of("abc"));
    const auto result = read_project(zip.finish());
    REQUIRE(result.value);
    CHECK(result.value->foreign[0].data.size() == 3);
    CHECK(result.value->foreign[1].data.empty());
    CHECK(has_issue(result.issues, IssueKind::damaged, "missing file 'a'"));
    CHECK(result.value->foreign_files.empty());
    CHECK(has_issue(result.issues, IssueKind::damaged, "unusable file '../b'"));
}

TEST_CASE("patterns can't claim unlimited memory") {
    std::string patterns;
    for (int i = 0; i < 40; ++i) {
        patterns += i > 0 ? "," : "";
        patterns += R"({"pattern": {"tracks": 1024, "lines": 1048576}})";
    }
    CHECK_FALSE(read_project(with_members("\"patterns\": [" + patterns + "]")).value);
}

TEST_CASE("a project that can't be saved without loss isn't saved") {
    auto project = tests::project_v1();
    project.bpm = 0;
    CHECK(write_project(project).error != "");
    CHECK(write_project(project).bytes.empty());

    project = tests::project_v1();
    project.foreign_members = {{"bpm", "1"}};
    CHECK(write_project(project).error != "");
    project.foreign_members = {{"x", "1, \"y\": 2"}};
    CHECK(write_project(project).error != "");

    project = tests::project_v1();
    project.foreign_files.push_back({"project.json", {}});
    CHECK(write_project(project).error != "");
}

TEST_CASE("a single module survives saving and loading") {
    for (const std::size_t slot : {2U, 3U}) {
        auto module = *tests::project_v1().modules[slot];
        const auto file = formats::write_module(module);
        REQUIRE(file.error == "");
        const auto result = formats::read_module(file.bytes);
        REQUIRE(result.value);
        module.inputs.clear(); // Links belong to the song.
        module.input_ports.clear();
        module.input_targets.clear();
        CHECK((*result.value == module));
        CHECK((formats::write_module(*result.value).bytes == file.bytes));
        // A song can't be opened as a module, nor the other way round.
        CHECK(read_project(file.bytes).error.find("single module") != std::string::npos);
    }
    const auto song = write_project(tests::project_v1()).bytes;
    CHECK(formats::read_module(song).error.find("a song") != std::string::npos);
    CHECK(formats::write_module(*tests::project_v1().modules[0]).error != ""); // The output.

    auto imported = formats::read_module(tests::small_module());
    REQUIRE(imported.value);
    CHECK(imported.value->inputs.empty());
    CHECK(formats::write_module(*imported.value).error == "");
}

TEST_CASE("bad module files are rejected or reported") {
    const auto with_module = [](std::string_view json, std::string_view other = {}) {
        formats::ZipWriter zip;
        zip.add("module.json", bytes_of(json));
        if (!other.empty()) {
            zip.add(other, bytes_of("x"));
        }
        return formats::read_module(zip.finish());
    };
    for (const auto* json :
         {"", "[]", "{}",
          R"({"format": "tracker-project", "version": 1, "module": {"type": "FM"}})",
          R"({"format": "tracker-module", "module": {"type": "FM"}})",
          R"({"format": "tracker-module", "version": 2, "module": {"type": "FM"}})",
          R"({"format": "tracker-module", "version": 1})",
          R"({"format": "tracker-module", "version": 1, "module": null})",
          R"({"format": "tracker-module", "version": 1, "module": {"name": "FM"}})"}) {
        CAPTURE(json);
        const auto result = with_module(json);
        CHECK_FALSE(result.value);
        CHECK(result.error != "");
    }
    const auto result = with_module(
        R"({"format": "tracker-module", "version": 1, "x": 1, "module": {"type": "FM", "inputs": [5]}})",
        "notes.txt");
    REQUIRE(result.value);
    CHECK(result.value->type == "FM");
    CHECK(result.value->inputs.empty());
    CHECK(has_issue(result.issues, IssueKind::damaged, "'x' is left out"));
    CHECK(has_issue(result.issues, IssueKind::damaged, "'notes.txt' is left out"));

    const auto file = formats::write_module(*tests::project_v1().modules[2]).bytes;
    for (std::size_t size = 0; size < file.size(); ++size) {
        CHECK_FALSE(formats::read_module(std::span(file).first(size)).value);
    }
    std::mt19937 random(2);
    for (int round = 0; round < 1000; ++round) {
        auto damaged = file;
        for (int i = 0; i < 3; ++i) {
            damaged[random() % damaged.size()] = static_cast<std::byte>(random() & 0xFFU);
        }
        const auto read = formats::read_module(damaged);
        CHECK((read.value || !read.error.empty()));
    }
}

TEST_CASE("bad choices of MIDI notes get their defaults") {
    const auto result = read_project(with_members(
        R"("modules": [null, {"type": "FM", "midi_notes": "always", "midi_channel": 17},
            {"type": "FM", "midi_notes": "sometimes", "midi_channel": 16},
            {"type": "FM", "midi_notes": 1, "midi_channel": -1}])"));
    REQUIRE(result.value);
    using When = core::MidiNotes::When;
    CHECK((result.value->modules[1]->midi_notes == core::MidiNotes{When::always, 0}));
    CHECK((result.value->modules[2]->midi_notes == core::MidiNotes{When::selected, 16}));
    CHECK((result.value->modules[3]->midi_notes == core::MidiNotes{}));
    CHECK(has_issue(result.issues, IssueKind::damaged, "bad value of 'midi_notes'"));
    CHECK(has_issue(result.issues, IssueKind::damaged, "bad value of 'midi_channel'"));
}

TEST_CASE("an unknown picture of a module is that of the view") {
    const auto result = read_project(with_members(
        R"("modules": [null, {"type": "FM", "picture": "hologram"}, {"type": "FM", "picture": 1},
            {"type": "FM", "picture": "stereo"}, {"type": "FM"}])"));
    REQUIRE(result.value);
    const auto& modules = result.value->modules;
    CHECK_FALSE(modules[1]->picture.has_value());
    CHECK_FALSE(modules[2]->picture.has_value());
    CHECK(modules[3]->picture == core::ModulePicture::stereo);
    CHECK_FALSE(modules[4]->picture.has_value());
    CHECK(std::ranges::count_if(result.issues, [](const auto& issue) {
              return issue.message.find("bad value of 'picture'") != std::string::npos;
          }) == 2);
}

TEST_CASE("bad MIDI assignments are left out") {
    const auto result = read_project(with_members(
        R"("modules": [null, {"type": "FM", "midi_controls": [
            {"controller": 2, "number": 7}, {"controller": 2, "number": 8}, {"number": 9},
            {"controller": 3, "channel": 17, "number": 120, "first": -1}, 5]}])"));
    REQUIRE(result.value);
    // Without a controller there is nothing to change; other bad values get their defaults.
    const std::vector<core::MidiControl> expected{{2, 0, 7, 0, 0x8000}, {3, 0, 0, 0, 0x8000}};
    CHECK((result.value->modules[1]->midi_controls == expected));
    CHECK(has_issue(result.issues, IssueKind::damaged, "bad value of 'controller'"));
    CHECK(has_issue(result.issues, IssueKind::damaged, "bad value of 'channel'"));

    auto project = tests::project_v1();
    project.modules[2]->midi_controls.push_back({1, 0, 5, 0, 1}); // Two for one controller.
    CHECK(write_project(project).error != "");
}

TEST_CASE("damaged project files load partly or are rejected") {
    const auto file = write_project(tests::project_v1()).bytes;
    for (std::size_t size = 0; size < file.size(); ++size) {
        CHECK_FALSE(read_project(std::span(file).first(size)).value);
    }
    std::mt19937 random(1);
    for (int round = 0; round < 3000; ++round) {
        auto damaged = file;
        for (int i = 0; i < 3; ++i) {
            damaged[random() % damaged.size()] = static_cast<std::byte>(random() & 0xFFU);
        }
        const auto result = read_project(damaged);
        CHECK((result.value || !result.error.empty()));
    }
}
