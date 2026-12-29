// The Vorbis player against SunVox 2.1.4d, whose figures these are; docs/vorbis-player.md says how
// they were measured.

#include "modules/vorbis_player.h"

#include "editor/module_types.h"
#include "editor/vorbis_file.h"
#include "formats/ogg_reader.h"
#include "tests/ogg_data.h"

#include <doctest/doctest.h>

#include <ostream> // doctest prints strings with it.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace tracker::modules;
namespace editor = tracker::editor;
namespace tests = tracker::tests;

namespace {

using Player = VorbisPlayer;
using Settings = std::vector<std::pair<std::size_t, std::int32_t>>;

Event note(std::uint32_t frame, NoteId id, int pitch = 60, std::int32_t velocity = 256) {
    Event event;
    event.type = EventType::note_on;
    event.offset = frame;
    event.note = id;
    event.value = 30720 - pitch * 256;
    event.velocity = velocity;
    return event;
}

Event at(std::uint32_t frame, EventType type, NoteId id = 0, std::int32_t value = 0) {
    Event event;
    event.type = type;
    event.offset = frame;
    event.note = id;
    event.value = value;
    return event;
}

Event change(std::uint32_t frame, std::uint16_t controller, std::int32_t value) {
    auto event = at(frame, EventType::controller, 0, value);
    event.controller = controller;
    return event;
}

std::vector<std::string> load(Player& module, const std::vector<tracker::core::ModuleData>& data) {
    std::vector<DataBlock> blocks;
    for (const auto& block : data) {
        blocks.push_back({block.index, block.bytes});
    }
    std::vector<std::string> issues;
    module.load_data(blocks, issues);
    return issues;
}

/// Both channels, in units of 16 bits.
std::array<std::vector<float>, 2> play(const Settings& settings, const std::vector<Event>& events) {
    constexpr std::uint32_t frames = 20000;
    Player module;
    CHECK(load(module, tests::vorbis_data()).empty());
    for (const auto& [number, value] : settings) {
        module.set_controller(number, value);
    }
    module.prepare(
        {.sample_rate = 44100, .max_frames = frames, .smoothing_frames = 0, .noise = nullptr});
    std::array sound{std::vector<float>(frames), std::vector<float>(frames)};
    const auto channels = module.process(
        {.frames = frames, .outputs = {sound[0].data(), sound[1].data()}, .events = events});
    CHECK(channels == 2);
    for (auto& channel : sound) {
        std::ranges::transform(channel, channel.begin(),
                               [](float value) { return value * 32768.0F; });
    }
    return sound;
}

} // namespace

TEST_CASE("the Vorbis player sounds like SunVox's") {
    struct Case {
        Settings settings;
        std::vector<Event> events;
        std::array<double, 8> left;
        std::array<double, 8> right;
    };
    const std::vector<Case> cases{
        {{},
         {note(0, 1)},
         {896.0, -3.0, -1059.0, 70.0, -37.0, 15833.0, 0.0, 0.0},
         {3974.0, -14458.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0}},
        {{{Player::volume, 128},
          {Player::original_speed, 0},
          {Player::finetune, 100},
          {Player::transpose, 144}},
         {note(0, 1, 72)},
         {966.0, -127.0, -1571.0, -695.5, 0.0, 0.0, 0.0, 0.0},
         {3630.0, -8.5, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0}},
        {{{Player::original_speed, 0},
          {Player::finetune, 100},
          {Player::transpose, 144},
          {Player::interpolation, 0}},
         {note(0, 1, 48, 128)},
         {-61.0, 319.5, -467.5, -543.5, 960.0, 5631.0, 5998.0, -1641.5},
         {271.5, 7934.0, 0.0, 0.0, 8172.0, 0.0, 0.0, -3426.5}},
        {{{Player::original_speed, 0}, {Player::finetune, -51}, {Player::transpose, 140}},
         {note(0, 1, 65)},
         {884.0, -5150.0, -15278.0, -9569.0, -1732.0, -4286.0, -3283.0, 0.0},
         {3938.0, 81.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0}},
        {{{Player::repeat, 1}},
         {note(0, 1)},
         {896.0, -3.0, -1059.0, 70.0, -37.0, 15833.0, -122.0, -15703.0},
         {3974.0, -14458.0, 0.0, 0.0, 0.0, 0.0, 543.0, 0.0}},
        {{{Player::polyphony, 2}},
         {note(0, 1), note(3000, 2, 60, 128)},
         {896.0, -3.0, -1059.0, 37.0, -36.5, 23891.5, 7915.0, 0.0},
         {3974.0, -14458.0, 0.0, -11.0, 0.0, 0.0, 0.0, 0.0}},
        {{},
         {note(0, 1), note(3000, 2, 60, 128)},
         {896.0, -3.0, -1059.0, -33.0, 0.5, 8058.5, 7915.0, 0.0},
         {3974.0, -14458.0, 0.0, -11.0, 0.0, 0.0, 0.0, 0.0}},
        {{{Player::ignore_note_off, 1}},
         {note(0, 1), at(3000, EventType::note_off, 1)},
         {896.0, -3.0, -1059.0, 70.0, -37.0, 15833.0, 0.0, 0.0},
         {3974.0, -14458.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0}},
        {{},
         {note(0, 1), at(3000, EventType::note_off, 1)},
         {896.0, -3.0, -1059.0, 0.0, 0.0, 0.0, 0.0, 0.0},
         {3974.0, -14458.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0}},
        // Transpose only counts for the next note, but the speed of the file at once.
        {{{Player::original_speed, 0}, {Player::finetune, 0}, {Player::transpose, 128}},
         {note(0, 1), change(3000, Player::transpose, 140),
          change(9000, Player::original_speed, 1)},
         {263.0, -10098.0, 11529.0, 14463.0, 11340.0, 7888.0, 6968.0, 0.0},
         {1844.0, 14250.0, 0.0, 0.0, 6599.0, 0.0, 0.0, 0.0}},
    };
    constexpr std::array<std::size_t, 8> frames{1, 500, 2999, 4000, 10100, 13229, 13230, 19000};
    for (std::size_t n = 0; n < cases.size(); ++n) {
        CAPTURE(n);
        const auto sound = play(cases[n].settings, cases[n].events);
        for (std::size_t i = 0; i < frames.size(); ++i) {
            CAPTURE(frames[i]);
            // SunVox decodes to 16 bits, and less exactly.
            CHECK(std::abs(static_cast<double>(sound[0][frames[i]]) - cases[n].left[i]) < 4.0);
            CHECK(std::abs(static_cast<double>(sound[1][frames[i]]) - cases[n].right[i]) < 4.0);
        }
    }
}

TEST_CASE("a Vorbis player can start in the middle of its file") {
    constexpr std::uint32_t length = 13230;
    const auto whole = play({}, {note(0, 1)});
    const auto silent = [](const auto& sound, std::uint32_t from) {
        return std::all_of(sound[0].begin() + from, sound[0].end(),
                           [](float value) { return value == 0.0F; });
    };
    for (const auto& [type, value, start] :
         {std::tuple{EventType::sample_offset, 4096, 4096U},
          std::tuple{EventType::relative_offset, 0x4000, length / 2},
          std::tuple{EventType::sample_offset, -5, 0U}}) {
        CAPTURE(value);
        const auto sound = play({}, {note(0, 1), at(0, type, 1, value)});
        CHECK(std::equal(sound[0].begin(), sound[0].begin() + (length - start),
                         whole[0].begin() + start));
        CHECK(silent(sound, length - start));
    }
    // Beyond the end there is silence, or the beginning if it repeats.
    for (const auto& [type, value] : {std::pair{EventType::sample_offset, 0x7FFFFFFF},
                                      std::pair{EventType::relative_offset, 0x8000}}) {
        CHECK(silent(play({}, {note(0, 1), at(100, type, 1, value)}), 100));
        const auto sound = play({{Player::repeat, 1}}, {note(0, 1), at(100, type, 1, value)});
        CHECK(std::equal(sound[0].begin() + 100, sound[0].begin() + 5000, whole[0].begin()));
    }
}

TEST_CASE("a Vorbis player that ignores note offs can still be silenced") {
    for (const auto type : {EventType::all_notes_off, EventType::stop}) {
        const auto sound = play({{Player::ignore_note_off, 1}}, {note(0, 1), at(1000, type)});
        CHECK(std::ranges::any_of(sound[0], [](float value) { return value != 0.0F; }));
        CHECK(std::all_of(sound[0].begin() + 1000, sound[0].end(),
                          [](float value) { return value == 0.0F; }));
    }
}

TEST_CASE("a Vorbis player without a usable file is silent") {
    auto damaged = tests::vorbis_data();
    damaged[0].bytes.resize(1000);
    for (const auto& data : {std::vector<tracker::core::ModuleData>{}, damaged}) {
        Player module;
        CHECK(load(module, data).size() == (data.empty() ? 0U : 1U));
        module.prepare({.sample_rate = 44100, .max_frames = 100, .noise = nullptr});
        std::array<float, 100> sound{};
        const std::vector<Event> events{note(0, 1), at(5, EventType::sample_offset, 1, 7)};
        CHECK(module.process(
                  {.frames = 100, .outputs = {sound.data(), sound.data()}, .events = events}) == 0);
    }
}

TEST_CASE("a Vorbis player gets a file, tuned like in SunVox") {
    const auto& type = *editor::find_module_type("Vorbis player");
    auto module = editor::make_module(type);
    CHECK(editor::vorbis_file(module).empty());
    const auto file = tests::read_test_file("tones.ogg");
    REQUIRE(editor::write_vorbis_file(module, file).empty());
    CHECK(std::ranges::equal(editor::vorbis_file(module), file));
    CHECK(module.data_slots == 1);
    const auto value = [&](std::size_t number) {
        return editor::controller_value(module, type.controllers[number]);
    };
    CHECK(value(Player::finetune) == 100);
    CHECK(value(Player::transpose) == 144);

    const auto before = module;
    CHECK(editor::write_vorbis_file(module, std::span(file).first(100)) ==
          "the OGG file is damaged");
    CHECK(module == before);
    REQUIRE(editor::write_vorbis_file(module, tests::read_test_file("surround.ogg")).empty());
    CHECK(module.data.size() == 1);

    auto other = editor::make_module(*editor::find_module_type("Sampler"));
    CHECK(editor::write_vorbis_file(other, file) == "this isn't a Vorbis player");
}

TEST_CASE("an OGG file is described without decoding it") {
    const auto file = tests::read_test_file("tones.ogg");
    const auto info = tracker::formats::read_ogg_info(file);
    REQUIRE(info);
    CHECK(info->sample_rate == 44100);
    CHECK(info->channels == 2);
    CHECK(info->seconds == doctest::Approx(0.3));
    CHECK_FALSE(tracker::formats::read_ogg_info({}));
    for (std::size_t size = 0; size < file.size(); size += 13) {
        const auto part = tracker::formats::read_ogg_info(std::span(file).first(size));
        CHECK((!part || part->sample_rate == 44100));
    }
}
