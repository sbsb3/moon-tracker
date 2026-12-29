// The FM against SunVox 2.1.4d, whose figures these are; docs/fm.md says how they were measured.

#include "engine/module_factory.h"
#include "formats/sunvox_import.h"
#include "modules/fm.h"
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
    event.key = pitch;
    return event;
}

Event end_of(std::uint32_t frame, NoteId id) {
    Event event;
    event.type = EventType::note_off;
    event.offset = frame;
    event.note = id;
    return event;
}

/// Both channels, in units of 16 bits.
std::array<std::vector<float>, 2> play(const Settings& settings, std::uint32_t frames,
                                       const std::vector<Event>& events,
                                       std::uint32_t rate = 44100) {
    Fm module;
    for (const auto& [number, value] : settings) {
        module.set_controller(number, value);
    }
    module.prepare(
        {.sample_rate = rate, .max_frames = frames, .smoothing_frames = 0, .noise = nullptr});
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

TEST_CASE("the FM sounds like SunVox's") {
    struct Case {
        Settings settings;
        std::array<double, 6> values;    ///< At 44100 Hz.
        std::array<double, 6> resampled; ///< At 48000 Hz.
        double right = 1.0;              ///< The right channel, compared with the left one.
    };
    const std::vector<Case> cases{
        {{},
         {0.0, 9.5, -148.2, -345.3, 2939.2, -5603.5},
         {0.0, 8.0, -34.1, -27.1, -1643.9, 6278.5}},
        {{{Fm::modulator_volume, 0}},
         {0.0, 9.3, -220.5, -1627.3, -3976.3, 1727.4},
         {0.0, 7.9, -49.8, -443.6, 1577.5, -5699.0}},
        {{{Fm::modulator_feedback, 200}},
         {0.0, 9.4, -395.8, -1743.5, -3696.3, -7710.8},
         {0.0, 8.4, 4.9, 698.0, -2892.2, -3826.0}},
        {{{Fm::panning, 32},
          {Fm::carrier_multiplier, 3},
          {Fm::modulator_multiplier, 0},
          {Fm::carrier_attack, 0}},
         {576.3, 10620.4, -15999.4, -9109.3, -6498.4, -10776.3},
         {527.8, 9887.3, -8940.2, 1982.3, -3621.3, -9523.6},
         0.25},
        {{{Fm::modulator_scaling, 2}, {Fm::modulator_attack, 0}, {Fm::modulator_volume, 200}},
         {0.5, -39.2, -10.6, 1612.1, 3573.5, -2780.7},
         {0.4, -31.0, 551.1, -1582.3, -1045.5, 4195.6}},
        {{{Fm::mode, 3}, {Fm::carrier_attack, 5}, {Fm::carrier_decay, 9}, {Fm::modulator_decay, 4}},
         {0.0, 0.0, -868.1, -3188.7, 8072.3, -5501.2},
         {0.0, 0.0, -209.3, -339.7, -6220.4, 6629.4}},
    };
    constexpr std::array<std::size_t, 6> frames{1, 20, 300, 900, 2000, 4000};
    for (std::size_t n = 0; n < cases.size(); ++n) {
        CAPTURE(n);
        for (const std::uint32_t rate : {44100U, 48000U}) {
            CAPTURE(rate);
            const auto sound = play(cases[n].settings, 5000, {note(0, 1, 40)}, rate);
            const auto& values = rate == 44100 ? cases[n].values : cases[n].resampled;
            for (std::size_t i = 0; i < frames.size(); ++i) {
                CAPTURE(frames[i]);
                const double left = sound[0][frames[i]];
                CHECK(std::abs(left - values[i]) < 1.0);
                CHECK(std::abs(static_cast<double>(sound[1][frames[i]]) - left * cases[n].right) <
                      0.5);
            }
        }
    }
}

TEST_CASE("notes of the FM end and take voices like SunVox's") {
    // The modulator's release of 0 lasts one step.
    const Settings settings{{Fm::carrier_attack, 1},
                            {Fm::carrier_release, 3},
                            {Fm::modulator_release, 0},
                            {Fm::polyphony, 1}};
    constexpr std::array<std::size_t, 7> frames{2999, 3000, 3010, 3031, 3032, 3100, 3300};
    const auto check = [&](const Event& event, const std::array<double, 7>& values) {
        const auto sound = play(settings, 5000, {note(0, 1, 40), event});
        for (std::size_t i = 0; i < frames.size(); ++i) {
            CAPTURE(frames[i]);
            CHECK(std::abs(static_cast<double>(sound[0][frames[i]]) - values[i]) < 1.0);
        }
    };
    check(end_of(3000, 1), {13359.8, 13416.1, 13626.3, 12781.3, 12725.1, 13455.5, -11562.8});
    check(note(3000, 2, 59), {13359.8, 13359.8, 9254.4, 2148.4, 1875.8, -2079.2, -11811.5});
}

TEST_CASE("the FM's sound doesn't depend on the block size at other rates") {
    // The conversion begins anew with a note after silence, wherever a block ends.
    const Settings settings{{Fm::carrier_release, 1}, {Fm::modulator_release, 1}};
    std::vector<Event> events{note(3, 1, 60), end_of(700, 1), note(2501, 2, 70), end_of(2600, 2),
                              note(2650, 3, 50)};
    for (const std::uint32_t rate : {22050U, 48000U, 96000U}) {
        CAPTURE(rate);
        const auto whole = play(settings, 6000, events, rate);
        for (const std::uint32_t size : {1U, 7U, 500U}) {
            CAPTURE(size);
            Fm module;
            for (const auto& [number, value] : settings) {
                module.set_controller(number, value);
            }
            module.prepare(
                {.sample_rate = rate, .max_frames = size, .smoothing_frames = 0, .noise = nullptr});
            std::array sound{std::vector<float>(6000), std::vector<float>(6000)};
            for (std::uint32_t start = 0; start < 6000; start += size) {
                const std::uint32_t frames = std::min(size, 6000 - start);
                std::vector<Event> now;
                for (auto event : events) {
                    if (event.offset >= start && event.offset < start + frames) {
                        event.offset -= start;
                        now.push_back(event);
                    }
                }
                static_cast<void>(
                    module.process({.frames = frames,
                                    .outputs = {sound[0].data() + start, sound[1].data() + start},
                                    .events = now}));
            }
            bool equal = true;
            for (std::size_t i = 0; i < 6000; ++i) {
                equal = equal && sound[0][i] * 32768.0F == whole[0][i];
            }
            CHECK(equal);
        }
    }
}

TEST_CASE("the FMs of old songs get their options") {
    const auto options = [](std::int32_t version) {
        const auto song = tracker::formats::import_sunvox(tracker::tests::SunvoxBuilder()
                                                              .chunk("SVOX")
                                                              .values("BVER", {version})
                                                              .values("SFFF", {8})
                                                              .text("STYP", "FM")
                                                              .chunk("SEND")
                                                              .file());
        REQUIRE(song.value);
        const auto& module = *song.value->modules.at(0);
        std::vector<std::int32_t> values;
        for (std::size_t i = Fm::old_voices; i < Fm::controller_count; ++i) {
            values.push_back(tracker::engine::stored_value(module, Fm::controller_info[i]));
        }
        return values;
    };
    using Values = std::vector<std::int32_t>;
    CHECK(options(0x103) == Values{1, 1});
    CHECK(options(0x01000000) == Values{1, 0});
    CHECK(options(0x02010300) == Values{1, 0});
    CHECK(options(0x02010301) == Values{0, 0});
}
