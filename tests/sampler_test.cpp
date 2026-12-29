// The Sampler against SunVox 2.1.4d, whose figures these are; docs/sampler.md says how they were
// measured.

#include "modules/sampler.h"
#include "tests/instrument_data.h"

#include <doctest/doctest.h>

#include <ostream> // doctest prints strings with it.

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using namespace tracker;
using namespace tracker::modules;
using tests::FineEnvelopeData;

namespace {

constexpr std::uint32_t tick = 882; ///< In frames, at 125 BPM.
using Settings = std::vector<std::pair<std::size_t, std::int32_t>>;

Event note(std::uint32_t frame, int pitch, int velocity = 256) {
    Event event;
    event.type = EventType::note_on;
    event.offset = frame;
    event.note = 1;
    event.value = 30720 - pitch * 256;
    event.velocity = velocity;
    return event;
}

Event release(std::uint32_t frame) {
    Event event;
    event.type = EventType::note_off;
    event.offset = frame;
    event.note = 1;
    return event;
}

Event change(std::uint32_t frame, std::uint32_t controller, std::int32_t value) {
    Event event;
    event.type = EventType::controller;
    event.offset = frame;
    event.controller = static_cast<std::uint16_t>(controller);
    event.value = value;
    return event;
}

FineEnvelopeData envelope(std::vector<std::pair<int, int>> points) {
    return {.flags = 1, .points = std::move(points)};
}

/// The envelope that keeps every note at its level.
const FineEnvelopeData steady = envelope({{0, 32768}, {200, 32768}});

struct Sound {
    bool rising = false; ///< From 1 to 600 / 1024, instead of a constant.
    int loop = 0;        ///< Of 200 frames, from the 100th.
};

struct Case {
    std::string name;
    Sound sound;
    Settings settings;
    std::vector<Event> events;
    std::array<std::uint32_t, 6> frames;
    std::array<double, 6> values; ///< In units of 16 bits, or in frames of a rising sound.
    FineEnvelopeData volume = steady;
    FineEnvelopeData pitch{};
};

std::vector<core::ModuleData> data_of(const Case& test) {
    tests::InstrumentData instrument;
    instrument.samples = {{.format = 2,
                           .frames = test.sound.rising ? 600U : 20000U,
                           .loop = test.sound.loop,
                           .loop_start = 100,
                           .loop_length = 200}};
    instrument.fine = {test.volume, FineEnvelopeData{}, test.pitch};
    auto data = tests::instrument_data(instrument);
    for (std::uint32_t i = 0; i < instrument.samples[0].frames; ++i) {
        const float value = test.sound.rising ? static_cast<float>(i + 1) / 1024.0F : 1.0F;
        tests::put(data[2].bytes, std::size_t{i} * 4, std::bit_cast<std::uint32_t>(value), 4);
    }
    return data;
}

std::vector<float> play(const std::vector<core::ModuleData>& data, const Settings& settings,
                        const std::vector<Event>& events, std::uint32_t frames) {
    Sampler module;
    std::vector<DataBlock> blocks;
    for (const auto& block : data) {
        blocks.push_back({block.index, block.bytes});
    }
    std::vector<std::string> issues;
    module.load_data(blocks, issues);
    CHECK(issues == std::vector<std::string>{});
    module.set_controller(Sampler::interpolation, 0);
    module.set_controller(Sampler::volume_interpolation, 0);
    for (const auto& [number, value] : settings) {
        module.set_controller(number, value);
    }
    module.prepare(
        {.sample_rate = 44100, .max_frames = frames, .smoothing_frames = 0, .noise = nullptr});
    std::array sound{std::vector<float>(frames), std::vector<float>(frames)};
    ProcessArgs args;
    args.frames = frames;
    args.outputs = {sound[0].data(), sound[1].data()};
    args.events = events;
    args.timing.tick_length = tick * 256;
    static_cast<void>(module.process(args));
    return sound[0];
}

} // namespace

TEST_CASE("the Sampler sounds like SunVox's") {
    using S = Sampler;
    constexpr std::array<std::uint32_t, 6> ticks{2, 884, 1766, 2648, 3530, 4412};
    constexpr std::array<std::uint32_t, 6> long_time{1000, 4000, 8000, 12000, 14000, 16000};
    const Sound rising{.rising = true};
    const Sound forward{.rising = true, .loop = 1};
    const Sound ping_pong{.rising = true, .loop = 2};
    const std::vector<Event> plain{note(0, 60)};
    const std::vector<Event> high{note(0, 77)};
    const auto falling = envelope({{0, 32768}, {20, 0}});
    const auto bend = envelope({{0, 16384}, {1, 19456}, {2, 16384}});
    const std::vector<Case> cases{
        {"levels of an envelope",
         {},
         {},
         plain,
         ticks,
         {1000, 1010, 1022, 1032, 1044, 1054},
         envelope({{0, 1000}, {7, 1077}, {20, 3}})},
        {"ramps between them",
         {},
         {{S::volume_interpolation, 1}},
         plain,
         {0, 881, 882, 1000, 1500, 1764},
         {32768, 32768, 32766, 32546, 31616, 31126},
         falling},
        {"attack",
         {},
         {{S::attack, 24576}},
         plain,
         ticks,
         {8192, 14336, 18944, 22400, 24992, 26936}},
        {"release",
         {},
         {{S::release, 24576}},
         {note(0, 60), release(890)},
         ticks,
         {32768, 32768, 24576, 18432, 13824, 10368}},
        {"tick length",
         {},
         {{S::tick_length, 100}},
         plain,
         {689, 690, 1378, 1379, 2067, 2068},
         {32768, 31128, 31128, 29490, 29490, 27852},
         falling},
        {"without an envelope",
         {},
         {},
         {note(0, 60), release(100)},
         {100, 101, 110, 120, 131, 132},
         {32768, 31744, 22528, 12288, 1024, 0},
         FineEnvelopeData{}},
        {"velocity that is ignored",
         {},
         {{S::ignore_velocity, 1}},
         {note(0, 60, 64)},
         {0, 1, 2, 3, 4, 5},
         {32768, 32768, 32768, 32768, 32768, 32768}},
        {"backwards",
         rising,
         {{S::reverse, 1}},
         high,
         {0, 1, 100, 300, 550, 600},
         {600, 598, 498, 296, 43, 0}},
        {"turned twice",
         rising,
         {},
         {note(0, 77), change(200, S::reverse, 1), change(300, S::reverse, 0)},
         {199, 200, 250, 300, 400, 650},
         {202, 203, 152, 102, 203, 456}},
        {"backwards into a loop",
         forward,
         {},
         {note(0, 77), change(50, S::reverse, 1)},
         {49, 50, 51, 100, 200, 300},
         {50, 150, 151, 201, 102, 203}},
        {"backwards into a ping-pong loop",
         ping_pong,
         {{S::reverse, 1}},
         high,
         {0, 100, 197, 250, 450, 650},
         {300, 198, 101, 155, 244, 160}},
        {"a loop until the release",
         {.rising = true, .loop = 5},
         {},
         {note(0, 77), release(500)},
         {250, 320, 499, 520, 600, 800},
         {254, 125, 106, 127, 208, 411}},
        {"spline",
         forward,
         {{S::interpolation, S::cubic}},
         high,
         {1, 100, 296, 297, 298, 500},
         {2.01, 102.25, 151.49, 95.95, 102.73, 107.26}},
        {"spline in a ping-pong loop",
         ping_pong,
         {{S::interpolation, S::cubic}},
         high,
         {1, 100, 296, 297, 298, 493},
         {2.01, 102.25, 300.1, 300.1, 299.3, 101.82}},
        {"pitch envelope",
         rising,
         {},
         plain,
         {800, 900, 1000, 1100, 1300, 1500},
         {304, 349, 425, 500, 0, 0},
         steady,
         bend},
        {"glides between its levels",
         rising,
         {{S::volume_interpolation, 1}},
         plain,
         {800, 1000, 1200, 1400, 1600, 1765},
         {304, 380, 466, 568, 0, 0},
         steady,
         bend},
        {"exact pitch",
         rising,
         {{S::interpolation, S::linear}, {S::exact_pitch, 1}},
         {note(0, 19)},
         long_time,
         {36.51, 143.02, 285.05, 427.07, 498.09, 569.1}},
        {"rounded pitch",
         rising,
         {{S::interpolation, S::linear}},
         {note(0, 19)},
         long_time,
         {36.46, 142.84, 284.68, 426.52, 497.44, 568.37}},
    };
    for (const auto& test : cases) {
        CAPTURE(test.name);
        const auto sound = play(data_of(test), test.settings, test.events, test.frames.back() + 1);
        // A note in the middle has half its level on both sides.
        const double scale = test.sound.rising ? 2048.0 : 65536.0;
        for (std::size_t i = 0; i < test.frames.size(); ++i) {
            CAPTURE(test.frames[i]);
            CHECK(std::abs(sound[test.frames[i]] * scale - test.values[i]) < 0.02);
        }
    }
}

TEST_CASE("a pitch envelope with a high gain turns over at 16 bits while it glides") {
    const auto sound = [](int level, int glides) {
        Case test;
        test.sound.rising = true;
        test.pitch = envelope({{0, level}});
        test.pitch.gain = 200;
        return play(data_of(test), {{Sampler::volume_interpolation, glides}}, {note(0, 19)}, 500);
    };
    // Down by 128 semitones becomes up by as many.
    CHECK(sound(0, 1) == sound(32768, 1));
    CHECK(sound(0, 0) != sound(32768, 0));
}

TEST_CASE("a newer instrument without blocks for its envelopes has those of the old points") {
    tests::InstrumentData instrument;
    instrument.samples = {{.format = 2, .frames = 20000}};
    instrument.volume = {.flags = 1, .points = {{0, 64}, {4, 0}}};
    auto data = tests::instrument_data(instrument);
    for (std::size_t i = 0; i < 20000; ++i) {
        tests::put(data[2].bytes, i * 4, std::bit_cast<std::uint32_t>(1.0F), 4);
    }
    tests::put(data[0].bytes, 252, 0x53414D50U, 4); // "PMAS".
    tests::put(data[0].bytes, 256, 4, 4);
    const auto sound = play(data, {}, {note(0, 60)}, 4000);
    for (std::uint32_t i = 0; i < 4; ++i) {
        CHECK(sound[i * tick + 2] == 0.5F * static_cast<float>(4 - i) / 4.0F);
    }
}

TEST_CASE("damaged envelopes of a Sampler are harmless") {
    tests::InstrumentData instrument;
    instrument.samples = {{.frames = 3000}};
    instrument.fine = {steady, steady, steady};
    const auto good = tests::instrument_data(instrument);
    for (std::size_t number = good.size() - 3; number < good.size(); ++number) {
        for (std::size_t size = 0; size <= good[number].bytes.size(); ++size) {
            auto data = good;
            data[number].bytes.resize(size);
            Sampler module;
            std::vector<DataBlock> blocks;
            for (const auto& block : data) {
                blocks.push_back({block.index, block.bytes});
            }
            std::vector<std::string> issues;
            module.load_data(blocks, issues);
            CHECK(issues.size() == (size > 0 && size < Sampler::envelope_header ? 1 : 0));
        }
    }
    // Points in the wrong order, and numbers of points that don't exist.
    auto odd = envelope({{5, 60000}, {3, 1}, {9, 2}});
    odd.flags = 7;
    odd.sustain = odd.loop_start = odd.loop_end = 60000;
    instrument.fine = {odd, odd, odd};
    for (const float value : play(tests::instrument_data(instrument), {}, {note(0, 60)}, 9000)) {
        REQUIRE(std::abs(value) <= 1.0F);
    }
}

namespace {

/// Plays a constant sound of 1 through an effect. Every note keeps its level.
std::vector<float> play_effect(std::vector<std::byte> file,
                               const std::vector<FineEnvelopeData>& envelopes,
                               const std::vector<Event>& events, std::uint32_t frames,
                               const Settings& settings = {}) {
    auto data = data_of({});
    tests::add_effect(data, std::move(file), envelopes);
    return play(data, settings, events, frames);
}

FineEnvelopeData for_effect(int controller, std::vector<std::pair<int, int>> points) {
    auto result = envelope(std::move(points));
    result.controller = controller;
    return result;
}

} // namespace

// In all of these, a level of 0.5 is that of the sound without the effect.
TEST_CASE("envelopes move the controllers of the effect inside a Sampler, as in SunVox") {
    const auto levels = [](const std::vector<float>& sound) {
        std::vector<float> result;
        for (std::uint32_t i = 0; i * tick + 2 < sound.size(); ++i) {
            result.push_back(sound[i * tick + 2]);
        }
        return result;
    };
    const std::vector<Event> plain{note(0, 60)};
    const auto amplifier = tests::effect_file("Amplifier", {});
    // The volume goes up to 1024, which is four times the sound.
    const auto rising = for_effect(0, {{0, 0}, {4, 32768}});
    using Levels = std::vector<float>;
    CHECK(levels(play_effect(amplifier, {rising}, plain, 5000)) == Levels{0, .5F, 1, 1.5F, 2, 2});

    auto changed = rising;
    changed.gain = 50;
    CHECK(levels(play_effect(amplifier, {changed}, plain, 4000)) == Levels{0, .25F, .5F, .75F, 1});
    changed.gain = 200; // A value beyond 16 bits begins again at 0.
    CHECK(levels(play_effect(amplifier, {changed}, plain, 4000)) == Levels{0, 1, 2, 2, 0});
    changed = rising;
    changed.velocity_influence = 100;
    CHECK(levels(play_effect(amplifier, {changed}, {note(0, 60, 128)}, 4000)) ==
          Levels{0, .125F, .25F, .375F, .5F});

    // With interpolation, the value moves in eight steps, one tick late.
    const auto smooth =
        play_effect(amplifier, {rising}, plain, 2000, {{Sampler::volume_interpolation, 1}});
    CHECK(smooth[990] == 0.0F);
    CHECK(smooth[1000] == 0.0625F);
    CHECK(smooth[1110] == 0.125F);

    // The steps are rounded down, also on the way down: one less than 32768 is a volume of 1023.
    const auto falling =
        play_effect(amplifier, {for_effect(0, {{0, 32768}, {1, 32767}, {2, 32767}})}, plain, 2000,
                    {{Sampler::volume_interpolation, 1}});
    CHECK(falling[880] == 2.0F);
    CHECK(falling[1000] == 2.0F * 1023.0F / 1024.0F);

    // So is the share of the velocity: 14303 of 32768 here, which is a volume of 446.
    changed = for_effect(0, {{0, 17504}});
    changed.velocity_influence = 30;
    CHECK(play_effect(amplifier, {changed}, {note(0, 60, 100)}, 10)[2] ==
          doctest::Approx(2.0 * 446 / 1024 * 100 / 256).epsilon(0.0001));

    // Of two envelopes for a controller, the last one counts. A switch takes its share too.
    CHECK(play_effect(amplifier, {for_effect(0, {{0, 8192}}), for_effect(0, {{0, 16384}})}, plain,
                      10)[2] == 1.0F);
    CHECK(play_effect(amplifier, {for_effect(3, {{0, 32767}})}, plain, 10)[2] == 0.5F);
    CHECK(play_effect(amplifier, {for_effect(3, {{0, 32768}})}, plain, 10)[2] == -0.5F);

    // The effect comes before volume and panning.
    const auto offset = tests::effect_file("Amplifier", {0, 128, 192}); // Only a constant of 0.5.
    CHECK(play_effect(offset, {for_effect(60, {{0, 0}})}, plain, 10)[2] == 0.25F);
    CHECK(play_effect(offset, {for_effect(60, {{0, 0}})}, plain, 10, {{Sampler::volume, 128}})[2] ==
          0.125F);
}

TEST_CASE("every note of a Sampler has an effect of its own, which ends with it") {
    const std::vector<Event> plain{note(0, 60)};
    const auto unused = for_effect(60, {{0, 0}});
    // A delay of 4 ms without the dry sound.
    const auto delay = tests::effect_file("Delay", {0, 256, 1000, 1000});
    const auto sound = play_effect(delay, {unused}, plain, 8000);
    const auto first = static_cast<std::size_t>(
        std::ranges::find_if(sound, [](float value) { return value != 0.0F; }) - sound.begin());
    REQUIRE(first < 4000);
    REQUIRE(first > 0);
    CHECK(sound[first] == 0.5F);
    // Without any envelope that is on, the effect is left out.
    auto off = unused;
    off.flags = 0;
    CHECK(play_effect(delay, {off}, plain, 10)[0] == 0.5F);

    // A note that takes the voice of another begins with an empty delay.
    auto second = note(5000, 60);
    second.note = 2;
    const auto taken =
        play_effect(delay, {unused}, {note(0, 60), second}, 9000, {{Sampler::polyphony, 1}});
    CHECK(taken[4999] == 0.5F);
    CHECK(taken[5100] == 0.0F);
    CHECK(taken[5000 + first - 1] == 0.0F);
    CHECK(taken[5000 + first] == 0.5F);

    // The effect has no tail.
    const auto ended =
        play_effect(delay, {unused}, {note(0, 60), release(4500)}, 6000, {{Sampler::release, 0}});
    CHECK(ended[4400] == 0.5F);
    CHECK(ended[5999] == 0.0F);
}

TEST_CASE("odd and damaged effects inside a Sampler are harmless") {
    const auto issues_with = [](std::vector<std::byte> file, bool inside = false) {
        auto data = data_of({});
        tests::add_effect(data, std::move(file), {for_effect(0, {{0, 32768}})});
        Sampler module;
        std::vector<DataBlock> blocks;
        for (const auto& block : data) {
            blocks.push_back({block.index, block.bytes});
        }
        std::vector<std::string> issues;
        module.load_data(blocks, issues);
        PrepareInfo info;
        info.max_frames = 100;
        info.inside_effect = inside;
        module.prepare(info);
        for (auto& issue : module.issues()) {
            issues.push_back(std::move(issue));
        }
        return issues;
    };
    const auto good = tests::effect_file("Echo", {256, 128});
    CHECK(issues_with(good).empty());
    CHECK(issues_with(tests::effect_file("Unknown", {})) ==
          std::vector<std::string>{"the effect inside, \"Unknown\", isn't available"});
    CHECK(issues_with(good, true) ==
          std::vector<std::string>{"an effect inside another one is left out"});
    CHECK(issues_with({std::byte{1}}).size() == 1);
    for (std::size_t size = 1; size < good.size(); ++size) {
        static_cast<void>(issues_with({good.begin(), good.begin() + static_cast<int>(size)}));
    }

    // Nobody plays a synth, so it is silent. A module without sound changes nothing.
    const std::vector<Event> plain{note(0, 60)};
    const auto unused = for_effect(60, {{0, 0}});
    CHECK(play_effect(tests::effect_file("Generator", {}), {unused}, plain, 10)[2] == 0.0F);
    CHECK(play_effect(tests::effect_file("Sampler", {}), {unused}, plain, 10)[2] == 0.0F);
    CHECK(play_effect(tests::effect_file("MultiSynth", {}), {unused}, plain, 10)[2] == 0.5F);
}
