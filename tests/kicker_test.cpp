// The Kicker against SunVox 2.1.4d, whose figures these are; docs/kicker.md says how they were
// measured.

#include "engine/module_factory.h"
#include "formats/sunvox_import.h"
#include "modules/kicker.h"
#include "tests/sunvox_builder.h"

#include <doctest/doctest.h>

#include <ostream> // doctest prints strings with it.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using namespace tracker::modules;

namespace {

using Settings = std::vector<std::pair<std::size_t, std::int32_t>>;

Event note(std::uint32_t frame, NoteId id, int pitch) {
    Event event;
    event.type = EventType::note_on;
    event.offset = frame;
    event.note = id;
    event.value = 30720 - pitch * 256;
    event.velocity = 256;
    return event;
}

/// Both channels, in units of 16 bits.
std::array<std::vector<float>, 2> play(const Settings& settings, std::uint32_t frames,
                                       const std::vector<Event>& events) {
    Kicker module;
    for (const auto& [number, value] : settings) {
        module.set_controller(number, value);
    }
    module.prepare(
        {.sample_rate = 44100, .max_frames = frames, .smoothing_frames = 0, .noise = nullptr});
    std::array sound{std::vector<float>(frames), std::vector<float>(frames)};
    static_cast<void>(module.process(
        {.frames = frames, .outputs = {sound[0].data(), sound[1].data()}, .events = events}));
    for (auto& channel : sound) {
        std::ranges::transform(channel, channel.begin(),
                               [](float value) { return value * 32768.0F; });
    }
    return sound;
}

} // namespace

TEST_CASE("the Kicker sounds like SunVox's") {
    struct Case {
        Settings settings;
        std::array<double, 6> values;
        double right = 1.0; ///< The right channel, compared with the left one.
    };
    const std::vector<Case> cases{
        {{}, {-32767.0, -14147.7, -16331.3, 9867.3, 5464.9, 2839.2}},
        {{{Kicker::waveform, Kicker::sine}}, {32768.0, 29387.6, 27478.1, 10217.7, -8487.1, 1592.7}},
        {{{Kicker::waveform, Kicker::sine}, {Kicker::anticlick, 1}, {Kicker::volume_boost, 300}},
         {0.0, -14073.8, -11122.6, 29459.2, -22775.6, 13718.4}},
        {{{Kicker::waveform, Kicker::sine}, {Kicker::attack, 20}, {Kicker::volume_boost, 512}},
         {76.0, 1521.5, 18370.2, -22983.9, 17241.6, -6868.1}},
        // The volume counts twice for the square wave, and the panning once.
        {{{Kicker::waveform, Kicker::square}, {Kicker::volume, 128}, {Kicker::panning, 64}},
         {-8191.8, -8135.3, -7302.9, 5833.2, -4198.4, 1226.1},
         0.5},
        {{{Kicker::waveform, Kicker::sine}, {Kicker::release, 20}, {Kicker::acceleration, 900}},
         {32768.0, 29277.4, 26888.4, -15530.8, 0.0, 0.0}},
        {{{Kicker::release, 3}}, {-32767.0, -13738.6, 3638.7, 0.0, 0.0, 0.0}},
        // In older songs.
        {{{Kicker::waveform, Kicker::sine}, {Kicker::old_times, 1}, {Kicker::weak_boost, 1}},
         {32768.0, 29373.1, 27489.9, 5721.8, 2959.2, -2227.0}},
        {{{Kicker::waveform, Kicker::sine},
          {Kicker::attack, 20},
          {Kicker::volume_boost, 512},
          {Kicker::old_times, 1},
          {Kicker::weak_boost, 1}},
         {85.0, 469.0, 3260.7, -9832.6, -19148.1, -19419.5}},
        {{{Kicker::waveform, Kicker::sine},
          {Kicker::attack, 20},
          {Kicker::volume_boost, 512},
          {Kicker::old_times, 1}},
         {85.0, 1706.5, 18479.3, -25923.2, -29063.1, -27665.1}},
    };
    constexpr std::array<std::size_t, 6> frames{1, 20, 300, 900, 2000, 4000};
    for (std::size_t n = 0; n < cases.size(); ++n) {
        CAPTURE(n);
        const auto sound = play(cases[n].settings, 5000, {note(0, 1, 40)});
        CHECK(sound[0][0] == 0.0F);
        for (std::size_t i = 0; i < frames.size(); ++i) {
            CAPTURE(frames[i]);
            const double left = sound[0][frames[i]];
            CHECK(std::abs(left - cases[n].values[i]) < 0.5);
            CHECK(std::abs(static_cast<double>(sound[1][frames[i]]) - left * cases[n].right) < 0.5);
        }
    }
}

TEST_CASE("a Kicker with fewer voices than before still plays the next note") {
    // The third note's voice would be the next one, but only two are left.
    Settings settings{{Kicker::polyphony, 3}, {Kicker::release, 1}};
    std::vector<Event> events{note(0, 1, 40), note(10, 2, 40)};
    Event fewer;
    fewer.type = EventType::controller;
    fewer.offset = 4000;
    fewer.controller = Kicker::polyphony;
    fewer.value = 1;
    events.push_back(fewer);
    events.push_back(note(4500, 3, 40));
    const auto sound = play(settings, 5000, events);
    CHECK(sound[0][4000] == 0.0F);
    CHECK(sound[0][4501] == -32767.0F);
}

TEST_CASE("the Kickers of old songs get their options") {
    const auto options = [](std::int32_t version) {
        const auto song = tracker::formats::import_sunvox(tracker::tests::SunvoxBuilder()
                                                              .chunk("SVOX")
                                                              .values("BVER", {version})
                                                              .values("SFFF", {8})
                                                              .text("STYP", "Kicker")
                                                              .chunk("SEND")
                                                              .file());
        REQUIRE(song.value);
        const auto& module = *song.value->modules.at(0);
        std::vector<std::int32_t> values;
        for (std::size_t i = Kicker::old_times; i < Kicker::controller_count; ++i) {
            values.push_back(tracker::engine::stored_value(module, Kicker::controller_info[i]));
        }
        return values;
    };
    using Values = std::vector<std::int32_t>;
    CHECK(options(0x103) == Values{1, 0, 1});
    CHECK(options(0x01000000) == Values{1, 0, 0});
    CHECK(options(0x01070000) == Values{1, 0, 0});
    CHECK(options(0x01070001) == Values{1, 1, 0});
    CHECK(options(0x010905FF) == Values{1, 1, 0});
    CHECK(options(0x01090600) == Values{0, 0, 0});
}
