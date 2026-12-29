// The effects that the archive doesn't have. The expected numbers are those of SunVox 2.1.4d,
// with the settings named; see docs/effect-modules.md.

#include "engine/engine.h"
#include "modules/registry.h"
#include "tests/playback_songs.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <numbers>
#include <ostream> // doctest prints strings with it.
#include <string_view>
#include <utility>
#include <vector>

using namespace tracker;
using namespace tracker::modules;
using namespace tracker::tests;

namespace {

constexpr std::uint32_t rate = 44100;

using Stereo = std::array<std::vector<float>, max_channels>;
using Settings = std::vector<std::pair<std::size_t, std::int32_t>>;
using Signal = std::function<std::array<float, max_channels>(std::uint32_t)>;

/// What a module makes of a signal, without smoothing.
Stereo run(std::string_view type, const Settings& settings, std::uint32_t frames,
           const Signal& signal, std::uint32_t sample_rate = rate,
           const std::vector<Event>& events = {}) {
    const auto module = create_from_sunvox_type(type);
    REQUIRE(module);
    for (const auto& [index, value] : settings) {
        module->set_controller(index, value);
    }
    module->prepare({.sample_rate = sample_rate, .max_frames = frames, .noise = nullptr});
    Stereo input{std::vector<float>(frames), std::vector<float>(frames)};
    Stereo output = input;
    for (std::uint32_t i = 0; i < frames; ++i) {
        const auto frame = signal(i);
        input[0][i] = frame[0];
        input[1][i] = frame[1];
    }
    CHECK(module->process({.frames = frames,
                           .inputs = {input[0].data(), input[1].data()},
                           .outputs = {output[0].data(), output[1].data()},
                           .events = events}) == 2);
    return output;
}

Signal constant(float left, float right) {
    return [=](std::uint32_t) { return std::array{left, right}; };
}

Signal impulse(float left, float right) {
    return
        [=](std::uint32_t i) { return i == 0 ? std::array{left, right} : std::array{0.0F, 0.0F}; };
}

/// The last frame of what comes out of a constant input.
std::array<float, max_channels> level(std::string_view type, const Settings& settings, float left,
                                      float right) {
    const auto output = run(type, settings, 1000, constant(left, right));
    return {output[0].back(), output[1].back()};
}

void check_frame(const std::array<float, max_channels>& frame, float left, float right) {
    CHECK(frame[0] == doctest::Approx(left).epsilon(0.0001));
    CHECK(frame[1] == doctest::Approx(right).epsilon(0.0001));
}

} // namespace

TEST_CASE("an Amplifier changes the wave in a fixed order") {
    enum : std::size_t { volume, balance, dc, inverse, width, absolute, fine, gain, bipolar };
    const auto amp = [](const Settings& settings, float left, float right) {
        return level("Amplifier", settings, left, right);
    };
    check_frame(amp({}, 0.25F, -0.1F), 0.25F, -0.1F);
    check_frame(amp({{volume, 512}}, 0.25F, 0.1F), 0.5F, 0.2F);
    check_frame(amp({{balance, 64}}, 0.25F, 0.1F), 0.25F, 0.05F);
    check_frame(amp({{balance, 192}}, 0.25F, 0.1F), 0.125F, 0.1F);
    check_frame(amp({{fine, 16384}}, 0.25F, 0.1F), 0.125F, 0.05F);
    check_frame(amp({{gain, 10}}, 0.001F, -0.001F), 0.01F, -0.01F);
    // The offset comes after the volume, then "absolute", then "inverse".
    check_frame(amp({{volume, 512}, {dc, 192}}, 0.25F, -0.25F), 1.0F, 0.0F);
    check_frame(amp({{dc, 0}, {absolute, 1}}, 0.25F, -0.1F), 0.75F, 1.1F);
    check_frame(amp({{dc, 192}, {inverse, 1}}, 0.25F, -0.1F), -0.75F, -0.4F);
    // A positive bipolar offset moves away from zero, a negative one towards it.
    check_frame(amp({{bipolar, 24576}}, 0.25F, -0.25F), 0.75F, -0.75F);
    check_frame(amp({{bipolar, 24576}}, 0.0F, 0.0F), 0.5F, 0.5F);
    check_frame(amp({{bipolar, 8192}}, 0.25F, -0.75F), 0.0F, -0.25F);
    // The width comes last.
    check_frame(amp({{width, 0}}, 0.25F, 0.1F), 0.175F, 0.175F);
    check_frame(amp({{width, 256}}, 0.25F, 0.1F), 0.325F, 0.025F);
    check_frame(amp({{width, 0}, {balance, 0}}, 0.25F, 0.1F), 0.125F, 0.125F);
}

TEST_CASE("a DC Blocker is a high-pass filter at 5 Hz") {
    for (const std::uint32_t sample_rate : {44100U, 96000U}) {
        const auto pole = static_cast<float>(1.0 - 10.0 * std::numbers::pi / sample_rate);
        const auto output = run("DC Blocker", {}, 100, constant(0.5F, 0.0F), sample_rate);
        CHECK(output[0][0] == 0.5F);
        CHECK(output[0][1] == doctest::Approx(0.5F * pole));
        CHECK(output[0][99] == doctest::Approx(0.5F * std::pow(pole, 99.0F)));
    }
    const auto mono = run("DC Blocker", {{0, 1}}, 4, impulse(1.0F, 0.5F));
    CHECK(mono[1] == mono[0]);
    CHECK(mono[0][0] == 1.0F);
}

TEST_CASE("an EQ at unity only delays by 3 frames, and its bands cross at 1000 and 5000 Hz") {
    const auto flat = run("EQ", {}, 16, impulse(1.0F, -0.5F));
    for (std::size_t i = 0; i < 16; ++i) {
        CHECK(flat[0][i] == doctest::Approx(i == 3 ? 1.0F : 0.0F));
        CHECK(flat[1][i] == doctest::Approx(i == 3 ? -0.5F : 0.0F));
    }
    const auto low = run("EQ", {{0, 512}}, 8, impulse(1.0F, 0.0F));
    CHECK(low[0][0] == doctest::Approx(0.000411).epsilon(0.01));
    CHECK(low[0][3] == doctest::Approx(1.005181).epsilon(0.00001));
    const auto high = run("EQ", {{2, 512}}, 8, impulse(1.0F, 0.0F));
    CHECK(high[0][0] == doctest::Approx(-0.236568).epsilon(0.0001));
    CHECK(high[0][3] == doctest::Approx(1.868918).epsilon(0.00001));
    // Slow rates leave the filters stable.
    const auto slow = run("EQ", {{0, 512}, {1, 0}, {2, 512}}, 4000, impulse(1.0F, 1.0F), 8000);
    CHECK(std::fabs(slow[0].back()) < 1.0e-6F);
}

TEST_CASE("a Compressor turns down what is above the threshold") {
    enum : std::size_t { volume, threshold, slope, attack, release, mode };
    const auto out = [](std::int32_t limit, std::int32_t percent, float input) {
        return run("Compressor", {{threshold, limit}, {slope, percent}, {attack, 0}}, 500,
                   constant(input, input))[0]
            .back();
    };
    CHECK(out(64, 100, 0.25F) == 0.25F);
    CHECK(out(64, 100, 0.5F) == doctest::Approx(0.25));
    CHECK(out(64, 50, 1.0F) == doctest::Approx(0.4));
    CHECK(out(64, 200, 2.0F) == doctest::Approx(0.13333).epsilon(0.001));
    CHECK(out(256, 200, 2.0F) == doctest::Approx(0.66667).epsilon(0.001));

    // Peak and RMS delay the sound by 1 ms.
    for (const std::int32_t kind : {0, 1, 2}) {
        const auto output = run("Compressor", {{mode, kind}}, 200, impulse(0.5F, 0.0F));
        const auto first = std::ranges::find_if(output[0], [](float s) { return s != 0.0F; });
        CHECK(first - output[0].begin() == (kind == 2 ? 0 : 44));
    }
    // Both channels get the gain that the louder one needs.
    const auto linked = run("Compressor", {{volume, 512}, {threshold, 128}, {attack, 0}}, 500,
                            constant(1.0F, 0.25F));
    CHECK(linked[0].back() == doctest::Approx(1.0));
    CHECK(linked[1].back() == doctest::Approx(0.25));
    // The RMS is that of both together.
    const auto together = [](float left, float right) {
        return run("Compressor", {{threshold, 64}, {attack, 0}, {mode, 1}}, 500,
                   constant(left, right))[0]
            .back();
    };
    CHECK(together(0.4F, 0.0F) == doctest::Approx(0.4 * 0.25 / 0.28284).epsilon(0.001));
    CHECK(together(0.4F, 0.2F) == doctest::Approx(0.4 * 0.25 / 0.31623).epsilon(0.001));
    CHECK(together(0.4F, 0.4F) == doctest::Approx(0.25).epsilon(0.001));
    // The release approaches unity gain in its time, here 100 ms.
    const auto released =
        run("Compressor", {{threshold, 128}, {attack, 0}, {release, 100}, {mode, 2}}, 4411 + 1,
            [](std::uint32_t i) {
                const float x = i == 0 ? 1.0F : 0.1F;
                return std::array{x, x};
            });
    CHECK(released[0][4410] / 0.1F == doctest::Approx(1.0 - 0.5 * std::exp(-1.0)).epsilon(0.001));
}

TEST_CASE("a Compressor's side chain controls the other inputs and isn't heard") {
    const auto play = [](std::int32_t number) {
        // Module 3 is louder than module 4. The first link is empty.
        auto song =
            make_song({make_output({5}), make_generator({128, 2, 128, 0, 0, 1, 1, 1}),
                       make_effect("Amplifier", {256}, {1}), make_effect("Amplifier", {512}, {1}),
                       make_effect("Amplifier", {64}, {1}),
                       make_effect("Compressor", {256, 8, 100, 0, 1, 2, number}, {-1, 3, 4})});
        song.global_volume = 256;
        auto pattern = make_pattern(1, 4);
        cell(pattern, 0, 0) = note(60, 1);
        place(song, std::move(pattern), 0);
        engine::Engine engine(std::make_shared<const core::Project>(std::move(song)),
                              {.sample_rate = rate, .smoothing = false});
        engine.start();
        std::vector<float> left(64);
        std::vector<float> right(64);
        engine.render(left, right);
        return std::fabs(left.back());
    };
    // With a slope of 100 %, the level becomes the threshold.
    constexpr float threshold = 8.0F / 256.0F;
    const float none = play(0);
    CHECK(none == doctest::Approx(threshold));
    CHECK(play(1) == none); // An empty link.
    CHECK(play(4) == none); // No link at all.
    // The second link is eight times as loud as the third. One is heard, at the gain that the
    // other calls for.
    CHECK(play(2) == doctest::Approx(threshold / 8));
    CHECK(play(3) == doctest::Approx(threshold * 8));
}

TEST_CASE("a Vibrato delays by up to 40 ms, in the shape of a sine") {
    enum : std::size_t { volume, amplitude, frequency, mono, set_phase, unit, exponential };
    constexpr float step = 1.0F / (1U << 20U);
    const auto delays = [&](const Settings& settings) {
        const auto ramp = [](std::uint32_t i) {
            const float value = static_cast<float>(i + 1) * step;
            return std::array{value, value};
        };
        auto output = run("Vibrato", settings, rate, ramp)[0];
        for (std::size_t i = 0; i < output.size(); ++i) {
            output[i] = static_cast<float>(i + 1) - output[i] / step;
        }
        return output;
    };
    // 4 Hz, the largest depth: a cycle is 11025 frames, and the middle delay 882.
    const auto full = delays({{amplitude, 256}, {frequency, 256}});
    CHECK(full[2 * 11025 / 2] == doctest::Approx(882).epsilon(0.01));
    CHECK(full[4 * 11025 / 4 + 2756] == doctest::Approx(1764).epsilon(0.01));
    CHECK(full[4 * 11025 / 4 - 2756] == doctest::Approx(0).scale(1764).epsilon(0.01));
    // A quarter of a cycle later, at the start.
    CHECK(delays({{amplitude, 256}, {set_phase, 64}})[2 * 11025] ==
          doctest::Approx(1764).epsilon(0.01));
    // Exponential amplitude squares the depth.
    const auto squared = delays({{amplitude, 64}, {exponential, 1}});
    CHECK(*std::ranges::max_element(squared) == doctest::Approx(110.25).epsilon(0.02));
}

TEST_CASE("a WaveShaper follows its curve") {
    // The curve of the measurements: point k is (k * 37) % 256 of 256.
    std::vector<std::byte> curve(512);
    for (std::size_t k = 0; k < 256; ++k) {
        const auto point =
            static_cast<std::uint16_t>((static_cast<double>(k * 37 % 256) / 256.0) * 65535.0 + 0.4);
        curve[k * 2] = static_cast<std::byte>(point & 0xFFU);
        curve[k * 2 + 1] = static_cast<std::byte>(point >> 8U);
    }
    enum : std::size_t { input_volume, mix, output_volume, symmetric, mode, dc };
    const auto shape = [&](Settings settings, float input) {
        settings.insert(settings.begin(), {dc, 0});
        const auto module = create_from_sunvox_type("WaveShaper");
        REQUIRE(module);
        const std::array<DataBlock, 1> blocks{{{0, curve}}};
        std::vector<std::string> issues;
        module->load_data(blocks, issues);
        CHECK(issues.empty());
        for (const auto& [index, value] : settings) {
            module->set_controller(index, value);
        }
        module->prepare({.sample_rate = rate, .max_frames = 1, .noise = nullptr});
        const float right = -input;
        std::array<float, max_channels> out{};
        CHECK(module->process({.frames = 1,
                               .inputs = {&input, &right},
                               .outputs = {&out[0], &out[1]},
                               .events = {}}) == 2);
        return std::array{out[0] * 32768.0F, out[1] * 32768.0F};
    };
    const auto left = [&](const Settings& settings, float input) {
        return static_cast<double>(shape(settings, input)[0]);
    };
    constexpr float point = 1.0F / 256.0F;

    CHECK(left({}, 10 * point) == doctest::Approx(14591.5).epsilon(0.0001));
    CHECK(left({}, -10 * point) == doctest::Approx(-14591.5).epsilon(0.0001));
    CHECK(left({}, 10.25F * point) == doctest::Approx(15775.5).epsilon(0.0001));
    CHECK(left({}, 1.5F) == doctest::Approx(27994.5).epsilon(0.0001));
    // Without interpolation.
    CHECK(left({{mode, 2}}, 10.25F * point) == doctest::Approx(14591.0).epsilon(0.0001));
    CHECK(left({{mode, 2}}, 1.0F) == doctest::Approx(28031.0).epsilon(0.0001));
    // The whole curve for the whole wave.
    CHECK(left({{symmetric, 0}}, -10 * point) == doctest::Approx(18175.0).epsilon(0.0001));
    CHECK(left({{symmetric, 0}}, 1.5F) == doctest::Approx(23258.0).epsilon(0.0001));
    CHECK(left({{symmetric, 0}, {mode, 2}}, 0.001F) == doctest::Approx(-1.0).epsilon(0.001));
    // The input counts as a 16 bit number, so this is point 126 and not 125.
    CHECK(left({{symmetric, 0}, {mode, 2}}, -0.015647F) ==
          doctest::Approx(-18944.0).epsilon(0.001));
    // Volumes and mix: the dry sound has no input volume, but the output volume.
    CHECK(left({{input_volume, 512}, {mix, 128}}, 10 * point) ==
          doctest::Approx(15231.75).epsilon(0.0001));
    CHECK(left({{mix, 0}, {input_volume, 512}, {output_volume, 512}}, 10 * point) ==
          doctest::Approx(2560.0).epsilon(0.0001));
    // Mono shapes the left channel for both.
    CHECK(shape({{mode, 1}}, 10 * point)[1] == doctest::Approx(14591.5).epsilon(0.0001));
    CHECK(shape({}, 10 * point)[1] == doctest::Approx(-14591.5).epsilon(0.0001));
}

TEST_CASE("a new WaveShaper has a straight curve, and reports a damaged one") {
    const auto output = run("WaveShaper", {{5, 0}}, 1, constant(0.3F, -0.7F));
    CHECK(output[0][0] == doctest::Approx(0.3F).epsilon(0.00001));
    CHECK(output[1][0] == doctest::Approx(-0.7F).epsilon(0.00001));
    // The DC filter, which is on at first, takes a constant away.
    const auto filtered = run("WaveShaper", {}, 100, constant(0.5F, 0.5F));
    CHECK(filtered[0][0] * 32768.0F == doctest::Approx(16384.0).epsilon(0.0001));
    CHECK(filtered[0][99] < filtered[0][0]);

    const auto module = create_from_sunvox_type("WaveShaper");
    REQUIRE(module);
    const std::vector<std::byte> short_curve(511);
    const std::array<DataBlock, 1> blocks{{{0, short_curve}}};
    std::vector<std::string> issues;
    module->load_data(blocks, issues);
    CHECK(issues.size() == 1);
}

namespace {

/// The controllers of the Filter Pro, by index.
namespace pro {
enum : std::size_t {
    volume,
    type,
    frequency,
    finetune,
    scale,
    exponential,
    q,
    gain,
    rolloff,
    response,
    mode,
    mix,
    lfo_frequency,
    lfo_amplitude,
    lfo_waveform,
    set_phase,
    unit
};
}

Event change(std::uint32_t offset, std::size_t controller, std::int32_t value) {
    Event event;
    event.type = EventType::controller;
    event.offset = offset;
    event.controller = static_cast<std::uint16_t>(controller);
    event.value = value;
    event.automation = -1;
    return event;
}

/// Something with sound at every frequency.
std::array<float, max_channels> hiss(std::uint32_t i) {
    const auto value = static_cast<float>(static_cast<int>(i * 7919U % 1009U) - 504) / 1024.0F;
    return {value, -value};
}

/// The frequency of the 6 dB low-pass filter at a frame, found from what it did there.
double cutoff(const Stereo& output, const Signal& signal, std::uint32_t frame) {
    const double before = output[0][frame - 1];
    const double step = (output[0][frame] - before) / (signal(frame)[0] - before);
    return -std::log(1.0 - step) * rate / (2.0 * std::numbers::pi);
}

/// Alternates, so that a low-pass filter never catches up.
std::array<float, max_channels> alternating(std::uint32_t i) {
    const float value = i % 2 == 0 ? 0.5F : -0.5F;
    return {value, value};
}

} // namespace

TEST_CASE("a Filter Pro has the responses of the cookbook filters") {
    // The first three frames of an impulse at 1000 Hz, Q 24576 and gain 24576, as SunVox does it.
    constexpr std::array<std::array<float, 3>, 11> expected{{
        {0.004996F, 0.019747F, 0.038691F},
        {0.981174F, -0.046748F, -0.064129F},
        {0.070015F, 0.136695F, 0.128783F},
        {0.013830F, 0.027001F, 0.025439F},
        {0.986170F, -0.027001F, -0.025439F},
        {0.972340F, -0.054003F, -0.050877F},
        {1.020807F, 0.040905F, 0.039092F},
        {1.017322F, 0.049156F, 0.077572F},
        {3.913284F, -0.189087F, -0.289257F},
        {0.132792F, 0.115158F, 0.099866F},
        {0.867208F, -0.115158F, -0.099866F},
    }};
    for (std::size_t kind = 0; kind < expected.size(); ++kind) {
        CAPTURE(kind);
        const auto output = run("Filter Pro",
                                {{pro::type, static_cast<std::int32_t>(kind)},
                                 {pro::frequency, 1000},
                                 {pro::q, 24576},
                                 {pro::gain, 24576}},
                                3, impulse(1.0F, -1.0F));
        for (std::size_t i = 0; i < 3; ++i) {
            CHECK(output[0][i] == doctest::Approx(expected[kind][i]).epsilon(0.0001));
            CHECK(output[1][i] == -output[0][i]);
        }
    }
}

TEST_CASE("a Filter Pro stacks filters, and places its frequency") {
    const auto at = [](Settings settings, std::uint32_t frame) {
        settings.insert(settings.begin(),
                        {{pro::frequency, 1000}, {pro::q, 24576}, {pro::gain, 24576}});
        const auto output = run("Filter Pro", settings, frame + 1, impulse(1.0F, 1.0F));
        return static_cast<double>(output[0][frame]);
    };
    const auto near = [](double value) { return doctest::Approx(value).epsilon(0.0001); };
    // Three filters in a row. A low-pass filter shares a high Q between them.
    CHECK(at({{pro::rolloff, 2}}, 20) == near(0.055349313));
    CHECK(at({{pro::type, 4}, {pro::rolloff, 2}}, 20) == near(0.047203980));
    CHECK(at({{pro::rolloff, 2}, {pro::q, 8192}}, 20) == near(0.000106202));
    // A peak is always one filter.
    CHECK(at({{pro::type, 6}, {pro::rolloff, 3}}, 20) == near(-0.035354093));
    // The exponential scale: 11000 is 5500 Hz.
    CHECK(at({{pro::frequency, 11000}, {pro::exponential, 1}, {pro::q, 16384}}, 2) ==
          near(0.400141716));
    // (1000 + 1) Hz at 200 %.
    CHECK(at({{pro::finetune, 2000}, {pro::scale, 200}}, 20) == near(-0.092784561));
    CHECK(at({{pro::volume, 16384}, {pro::mix, 8192}}, 0) == near(0.375624537));
}

TEST_CASE("a Filter Pro keeps its frequencies in Hz, below half the sample rate") {
    const auto at = [](std::int32_t hertz, std::uint32_t sample_rate) {
        return run("Filter Pro", {{pro::frequency, hertz}}, 100, hiss, sample_rate);
    };
    // Frame for frame, a filter at half the rate is one at twice the frequency.
    CHECK(at(1000, 22050) == at(2000, 44100));
    // Frequencies that the rate can't hold stop where the highest one is at 44100 Hz.
    CHECK(at(12000, 22050) == at(22000, 44100));
    CHECK(at(22000, 22050) == at(11000, 22050));
}

TEST_CASE("a Filter Pro moves its settings 200 times a second") {
    // A peak without gain changes nothing, so only the volume is heard.
    const auto output = run("Filter Pro", {{pro::type, 6}, {pro::response, 500}}, 700,
                            constant(0.5F, 0.5F), rate, {change(0, pro::volume, 0)});
    CHECK(output[0][220] == doctest::Approx(0.5F));
    CHECK(output[0][221] == doctest::Approx(0.25F));
    CHECK(output[0][441] == doctest::Approx(0.125F));
    CHECK(output[0][662] == doctest::Approx(0.0625F));
    // At the highest response, a change takes effect where it happens.
    const auto at_once = run("Filter Pro", {{pro::type, 6}, {pro::response, 1000}}, 10,
                             constant(0.5F, 0.5F), rate, {change(5, pro::volume, 0)});
    CHECK(at_once[0][4] == doctest::Approx(0.5F));
    CHECK(at_once[0][5] == 0.0F);
}

TEST_CASE("a Filter Pro fades into a changed filter in its modes with smoothing") {
    const auto play = [](std::int32_t mode, bool changed) {
        std::vector<Event> events;
        if (changed) {
            events.push_back(change(0, pro::frequency, 11000));
        }
        return run("Filter Pro", {{pro::frequency, 1000}, {pro::response, 500}, {pro::mode, mode}},
                   500, hiss, rate, events);
    };
    const auto before = play(0, false);
    const auto switched = play(0, true);
    const auto faded = play(2, true);
    // The first step is at frame 221, and the fade lasts 220 frames.
    for (const std::uint32_t i : {0U, 100U, 219U}) {
        CHECK(faded[0][221 + i] ==
              doctest::Approx(before[0][221 + i] + (switched[0][221 + i] - before[0][221 + i]) *
                                                       static_cast<float>(i) / 220.0F)
                  .epsilon(0.0001));
    }
}

TEST_CASE("a Filter Pro starts from silence if its frequency falls below half") {
    const auto play = [](std::int32_t from, std::int32_t to) {
        const auto changed = run("Filter Pro", {{pro::frequency, from}, {pro::response, 1000}}, 200,
                                 hiss, rate, {change(100, pro::frequency, to)});
        const auto fresh = run("Filter Pro", {{pro::frequency, to}}, 100,
                               [](std::uint32_t i) { return hiss(i + 100); });
        return std::equal(fresh[0].begin(), fresh[0].end(), changed[0].begin() + 100);
    };
    CHECK(play(3000, 1499));
    CHECK_FALSE(play(3000, 1500));
    CHECK_FALSE(play(1000, 8000));
}

TEST_CASE("the LFO of a Filter Pro moves in steps") {
    const auto play = [](Settings settings, const std::vector<Event>& events = {}) {
        settings.insert(settings.begin(), {{pro::type, 9},
                                           {pro::frequency, 11000},
                                           {pro::lfo_frequency, 1},
                                           {pro::unit, 2},
                                           {pro::lfo_amplitude, 32768}});
        return run("Filter Pro", settings, 12000, alternating, rate, events);
    };
    const auto near = [](double value) { return doctest::Approx(value).epsilon(0.001); };
    // A rising saw at 1 Hz. It moves 1000 times a second, by 1/256 of its height at most, and
    // still shows where it started after the first step.
    const auto saw = play({{pro::lfo_waveform, 1}});
    CHECK(cutoff(saw, alternating, 1) == near(22000.0 / 512));
    CHECK(cutoff(saw, alternating, 100) == near(22000.0 / 512));
    CHECK(cutoff(saw, alternating, 150) == near(2 * 22000.0 / 512));
    CHECK(cutoff(saw, alternating, 11040) == near(5500.0));
    // The swing stays within the range, around the nearest frequency that allows it.
    const auto square =
        play({{pro::frequency, 1000}, {pro::lfo_amplitude, 8192}, {pro::lfo_waveform, 3}});
    CHECK(cutoff(square, alternating, 100) == near(2750.0 + 2750.0 * 255 / 256));
    // Set phase, and a note that goes back to it.
    CHECK(cutoff(play({{pro::lfo_waveform, 1}, {pro::set_phase, 128}}), alternating, 1) ==
          near(11000.0 + 11000.0 / 256));
    Event note;
    note.type = EventType::note_on;
    note.offset = 11040;
    const auto restarted = play({{pro::lfo_waveform, 1}}, {note});
    CHECK(cutoff(restarted, alternating, 11041) == near(22000.0 / 512));
}

namespace {

namespace mod {
enum : std::size_t { volume, type, mono, max_delay, interpolation };
}

/// What a Modulator makes of its links. Nulls stand for links that were removed.
Stereo modulate(const Settings& settings, const std::vector<const Stereo*>& sources,
                const std::vector<Event>& events = {}, std::uint32_t sample_rate = rate) {
    const auto module = create_from_sunvox_type("Modulator");
    REQUIRE(module);
    for (const auto& [index, value] : settings) {
        module->set_controller(index, value);
    }
    std::vector<InputLink> links;
    std::size_t frames = 0;
    for (const auto* source : sources) {
        links.push_back({});
        if (source != nullptr) {
            links.back() = {(*source)[0].data(), (*source)[1].data()};
            frames = (*source)[0].size();
        }
    }
    const auto length = static_cast<std::uint32_t>(frames);
    module->prepare({.sample_rate = sample_rate, .max_frames = length, .noise = nullptr});
    Stereo output{std::vector<float>(frames), std::vector<float>(frames)};
    CHECK(module->process({.frames = length,
                           .outputs = {output[0].data(), output[1].data()},
                           .events = events,
                           .links = links}) == 2);
    return output;
}

Stereo steady(float left, float right, std::size_t frames = 4) {
    return {std::vector<float>(frames, left), std::vector<float>(frames, right)};
}

/// One frame of sound at `at`.
Stereo click(std::size_t at, std::size_t frames) {
    auto result = steady(0.0F, 0.0F, frames);
    result[0][at] = result[1][at] = 1.0F;
    return result;
}

} // namespace

TEST_CASE("a Modulator applies each further input to the first one in turn") {
    const auto carrier = steady(0.5F, 0.25F);
    const auto first = steady(0.5F, 0.5F);
    const auto second = steady(-0.25F, -0.25F);
    // In the order of the types; the two phase types are left out.
    const std::array<std::array<float, max_channels>, 11> expected{{{-0.0625F, -0.03125F},
                                                                    {},
                                                                    {},
                                                                    {0.75F, 0.5F},
                                                                    {0.25F, 0.0F},
                                                                    {-0.25F, -0.25F},
                                                                    {0.5F, 0.5F},
                                                                    {0.5F, 0.0F},
                                                                    {-0.25F, -1.0F},
                                                                    {-0.25F, 0.25F},
                                                                    {0.5F, 0.5F}}};
    for (std::int32_t kind = 0; kind < 11; ++kind) {
        if (kind == 1 || kind == 2) {
            continue;
        }
        CAPTURE(kind);
        const auto output = modulate({{mod::type, kind}}, {&carrier, &first, &second});
        CHECK(output[0][3] == expected[static_cast<std::size_t>(kind)][0]);
        CHECK(output[1][3] == expected[static_cast<std::size_t>(kind)][1]);
    }
    // The bitwise types work on 16 bit numbers, cut towards zero and clipped.
    const auto loud = steady(-2.0F, 0.1F);
    const auto silent = steady(0.0F, 0.0F);
    const auto bits = modulate({{mod::type, 8}}, {&loud, &silent});
    CHECK(bits[0][0] == -1.0F);
    CHECK(bits[1][0] == 3276.0F / 32768.0F);
}

TEST_CASE("a Modulator's carrier is its first link that is there") {
    const auto carrier = steady(0.5F, 0.25F);
    const auto other = steady(0.25F, 0.25F);
    const auto silent = steady(0.0F, 0.0F);
    CHECK(modulate({}, {nullptr, &carrier, nullptr, &other})[0][0] == 0.125F);
    // Without a modulator, the carrier passes. A silent one is not the same.
    CHECK(modulate({}, {&carrier})[0][0] == 0.5F);
    CHECK(modulate({}, {&carrier, &silent})[0][0] == 0.0F);
    CHECK(modulate({{mod::volume, 128}}, {&carrier})[1][0] == 0.125F);
    // Mono takes the left channel of every input.
    const auto mono = modulate({{mod::mono, 1}}, {&carrier, &carrier});
    CHECK(mono[0][0] == 0.25F);
    CHECK(mono[1][0] == 0.25F);
}

TEST_CASE("a Modulator delays its carrier by what the others say") {
    const auto carrier = click(10, 4000);
    // The longest delay is 40 ms, less one frame: 1763 frames at 44100 Hz.
    const auto at = [&](std::int32_t kind, float value, std::int32_t interpolation,
                        std::size_t delay) {
        const auto modulator = steady(value, value, 4000);
        const auto output = modulate({{mod::type, kind}, {mod::interpolation, interpolation}},
                                     {&carrier, &modulator});
        return static_cast<double>(output[0][10 + delay]);
    };
    const auto near = [](double value) { return doctest::Approx(value).epsilon(0.001); };
    // Phase modulation swings around half of it, 881.5 frames.
    CHECK(at(1, 0.0F, 1, 881) == near(0.5));
    CHECK(at(1, 0.0F, 1, 882) == near(0.5));
    CHECK(at(1, 0.0F, 0, 881) == 1.0);
    CHECK(at(1, 0.5F, 1, 1322) == near(0.75));
    CHECK(at(1, 1.5F, 1, 1763) == 1.0);
    CHECK(at(1, -1.5F, 1, 0) == 1.0);
    // Absolute phase modulation starts at no delay.
    CHECK(at(2, 0.0F, 2, 0) == 1.0);
    CHECK(at(2, -0.5F, 1, 881) == near(0.5));
    CHECK(at(2, 1.0F, 1, 1763) == 1.0);
    // A spline reads two more frames.
    CHECK(at(1, 0.0F, 2, 880) == near(-0.0625));
    CHECK(at(1, 0.0F, 2, 881) == near(0.5625));
    // Several modulators are added up, before the sign is dropped.
    const auto up = steady(0.5F, 0.5F, 4000);
    const auto down = steady(-0.25F, -0.25F, 4000);
    const auto sum = modulate({{mod::type, 2}}, {&carrier, &up, &down});
    CHECK(sum[0][10 + 440] == near(0.25));
    CHECK(sum[0][10 + 441] == near(0.75));
    // The setting of the longest delay counts in seconds, at any rate.
    const auto slow = steady(1.0F, 1.0F, 4000);
    CHECK(modulate({{mod::type, 1}, {mod::max_delay, 1}}, {&carrier, &slow}, {},
                   22050)[0][10 + 1763] == 1.0F);
}

TEST_CASE("a Modulator's delay line stands still while another type is selected") {
    const auto carrier = click(10, 3000);
    const auto silent = steady(0.0F, 0.0F, 3000);
    // The click goes in at frame 10. From frame 100 to 400, the type is "add".
    const auto output = modulate({{mod::type, 1}, {mod::interpolation, 0}}, {&carrier, &silent},
                                 {change(100, mod::type, 3), change(400, mod::type, 1)});
    CHECK(output[0][10 + 881] == 0.0F);
    CHECK(output[0][10 + 881 + 300] == 1.0F);
}

namespace {

namespace shifter {
enum : std::size_t { volume, pitch, pitch_scale, feedback, grain_size, mode, bypass };
}

/// Frames where a sound isn't silent, with its value times `scale`.
std::vector<std::pair<std::uint32_t, double>> peaks(const std::vector<float>& sound, double scale) {
    std::vector<std::pair<std::uint32_t, double>> result;
    for (std::uint32_t i = 0; i < sound.size(); ++i) {
        if (sound[i] != 0.0F) {
            result.emplace_back(i, sound[i] * scale);
        }
    }
    return result;
}

Signal click_at(std::uint32_t at) {
    return [=](std::uint32_t i) {
        const float value = i == at ? 1.0F : 0.0F;
        return std::array{value, value};
    };
}

Event note_event(std::uint32_t offset, std::int32_t semitones) {
    Event event;
    event.type = EventType::note_on;
    event.offset = offset;
    event.value = pitch_base - (60 + semitones) * 256;
    event.velocity = max_velocity;
    event.note = 1;
    return event;
}

} // namespace

TEST_CASE("a Pitch Shifter reads the sound twice, half a grain apart") {
    // A grain of 64 is a sixteenth of a second, and its half 1378 frames.
    constexpr double half = 1378.0;
    // An octave up, the readers come one frame closer with every frame. From SunVox: a click
    // 1024 frames after the start comes out at these frames, with these levels.
    const auto up =
        peaks(run("Pitch shifter", {{shifter::pitch, 720}}, 6000, click_at(1024))[0], half);
    const std::array<std::pair<std::uint32_t, double>, 4> expected{{{1024 + 177, 177.002},
                                                                    {1024 + 866, 866.002},
                                                                    {1024 + 1555, 1200.998},
                                                                    {1024 + 2244, 511.998}}};
    REQUIRE(up.size() == expected.size());
    for (std::size_t i = 0; i < up.size(); ++i) {
        CHECK(up[i].first == expected[i].first);
        CHECK(up[i].second == doctest::Approx(expected[i].second).epsilon(1e-5));
    }
    // An octave down, it takes every frame twice.
    const auto down =
        peaks(run("Pitch shifter", {{shifter::pitch, 480}}, 6000, click_at(1024))[0], half);
    REQUIRE(down.size() == 3);
    CHECK(down[0].first == 1024 + 1023);
    CHECK(down[0].second == doctest::Approx(512.019).epsilon(1e-5));
    CHECK(down[1].second == doctest::Approx(1024.038).epsilon(1e-5));
    CHECK(down[2].second == doctest::Approx(512.503).epsilon(1e-5));
    // Without a shift, everything comes out late, but only once.
    const auto same = peaks(run("Pitch shifter", {}, 6000, click_at(5))[0], 1.0);
    REQUIRE(same.size() == 1);
    CHECK(same[0].first == 5 + 1378);
    CHECK(same[0].second == 1.0);
}

TEST_CASE("a Pitch Shifter's grain is a share of a second, of at least 8 frames") {
    const auto delay = [](std::int32_t grain, std::uint32_t sample_rate) {
        const auto found = peaks(run("Pitch shifter", {{shifter::grain_size, grain}}, 20000,
                                     click_at(0), sample_rate)[0],
                                 1.0);
        REQUIRE(found.size() == 1);
        return found[0].first;
    };
    CHECK(delay(0, 44100) == 4);
    CHECK(delay(0, 48000) == 4);
    CHECK(delay(0, 96000) == 8);
    CHECK(delay(1, 44100) == 21);
    CHECK(delay(256, 44100) == 5512);
    CHECK(delay(256, 96000) == 12000);
    CHECK(delay(256, 8000) == 1000);
}

TEST_CASE("a Pitch Shifter bypasses itself without a shift") {
    const auto level = [](const Settings& settings, std::uint32_t frame,
                          const std::vector<Event>& events = {}) {
        return static_cast<double>(run("Pitch shifter", settings, frame + 1, constant(1.0F, 1.0F),
                                       rate, events)[0][frame]) *
               32768.0;
    };
    // The sound arrives at frame 1378; before that, only the unchanged input is heard.
    CHECK(level({{shifter::bypass, 0}}, 1000) == 0.0);
    CHECK(level({{shifter::bypass, 1}}, 39) == 29.0);
    CHECK(level({{shifter::bypass, 1}}, 1000) == 744.0);
    CHECK(level({{shifter::bypass, 2}}, 1000) == 2973.0);
    // Not with feedback, and not if there is a shift. What rounds to none is none.
    CHECK(level({{shifter::bypass, 2}, {shifter::feedback, 1}}, 1000) == 0.0);
    CHECK(level({{shifter::bypass, 2}, {shifter::pitch, 601}, {shifter::pitch_scale, 16}}, 499) <
          0.5 * level({{shifter::bypass, 2}}, 499));
    CHECK(level({{shifter::bypass, 2}, {shifter::pitch, 601}, {shifter::pitch_scale, 15}}, 499) ==
          1484.0);
    // The volume only counts for the changed sound.
    CHECK(level({{shifter::bypass, 2}, {shifter::volume, 0}}, 12000) == 32768.0);
}

TEST_CASE("notes set the pitch of a Pitch Shifter, whatever its scale is") {
    const auto after = [](std::int32_t scale, const Event& event) {
        const auto module = create_from_sunvox_type("Pitch shifter");
        REQUIRE(module);
        module->set_controller(shifter::pitch_scale, scale);
        module->prepare({.sample_rate = rate, .max_frames = 1, .noise = nullptr});
        std::array<float, 1> left{};
        std::array<float, 1> right{};
        const std::array events{event};
        static_cast<void>(module->process({.frames = 1,
                                           .inputs = {left.data(), right.data()},
                                           .outputs = {left.data(), right.data()},
                                           .events = events}));
        return module->controller(shifter::pitch);
    };
    CHECK(after(100, note_event(0, 12)) == 720);
    CHECK(after(100, note_event(0, -12)) == 480);
    CHECK(after(100, note_event(0, 0)) == 600);
    // Values from SunVox, for a pitch between two notes.
    Event between = note_event(0, 0);
    between.value = 15867;
    CHECK(after(100, between) == 581);
    CHECK(after(50, between) == 561);
    CHECK(after(90, between) == 578);
    CHECK(after(200, between) == 591);
    // The controller stops at its limit, but the sound doesn't.
    const Signal sine = [](std::uint32_t i) {
        const auto value = static_cast<float>(std::sin(i * 0.05));
        return std::array{value, value};
    };
    const std::vector<Event> octave{note_event(0, 12)};
    CHECK(after(10, octave[0]) == 1200);
    CHECK(run("Pitch shifter", {{shifter::pitch_scale, 10}}, 5000, sine, rate, octave)[0] ==
          run("Pitch shifter", {{shifter::pitch, 720}}, 5000, sine)[0]);
}

TEST_CASE("a Pitch Shifter feeds its output back, and has mono and rough modes") {
    // Without a shift, a click repeats every 1378 frames, at half the level.
    const auto echo =
        peaks(run("Pitch shifter", {{shifter::feedback, 128}}, 4200, click_at(0))[1], 1.0);
    REQUIRE(echo.size() == 3);
    CHECK(echo[1] == std::pair{2756U, 0.5});
    CHECK(echo[2] == std::pair{4134U, 0.25});
    const auto mono = run("Pitch shifter", {{shifter::mode, 1}}, 1500, constant(0.5F, 0.25F));
    CHECK(mono[1][1400] == 0.5F);
    // The rough modes take one frame instead of a value between two.
    const auto clicks = [](std::int32_t mode) {
        return peaks(run("Pitch shifter", {{shifter::pitch, 480}, {shifter::mode, mode}}, 6000,
                         click_at(1024))[0],
                     1378.0);
    };
    CHECK(clicks(0).size() == 3);
    CHECK(clicks(2).size() == 2);
}

TEST_CASE("a Smooth moves no faster than it may") {
    enum : std::size_t { rise, fall, fall_is_rise, scale, mode, mono };
    const Signal block = [](std::uint32_t i) {
        return i >= 50 && i < 300 ? std::array{0.5F, -0.25F} : std::array{0.0F, 0.0F};
    };
    const auto check = [&](const Settings& settings, std::array<double, 4> left,
                           std::array<double, 4> right) {
        const auto output = run("Smooth", settings, 600, block);
        std::size_t i = 0;
        for (const std::size_t frame : {51U, 100U, 301U, 599U}) {
            CAPTURE(frame);
            CHECK(output[0][frame] == doctest::Approx(left[i]).epsilon(0.00001));
            CHECK(output[1][frame] == doctest::Approx(right[i]).epsilon(0.00001));
            ++i;
        }
    };
    check({}, {0.2267574, 0.5, 0.2732427, 0.0}, {-0.2267574, -0.25, -0.02324264, 0.0});
    check({{rise, 1000}, {fall, 20000}}, {0.04535148, 0.5, 0.0, 0.0},
          {-0.25, -0.25, -0.2046485, 0.0});
    check({{rise, 1000}, {fall, 20000}, {fall_is_rise, 1}}, {0.04535148, 0.5, 0.4546485, 0.0},
          {-0.04535148, -0.25, -0.2046485, 0.0});
    check({{scale, 50}}, {0.1133787, 0.5, 0.3866213, 0.0}, {-0.1133787, -0.25, -0.1366213, 0.0});
    check({{mode, 1}, {rise, 1000}, {fall, 20000}}, {0.1239747, 0.4996507, 0.001674599, 0.0},
          {-0.2491627, -0.25, -0.1880126, 0.0});
    check({{mode, 1}, {scale, 50}}, {0.2547621, 0.5, 0.2452379, 0.0},
          {-0.127381, -0.25, -0.1226189, 0.0});
    check({{mono, 1}}, {0.2267574, 0.5, 0.2732427, 0.0}, {0.2267574, 0.5, 0.2732427, 0.0});
    check({{rise, 0}, {fall, 0}}, {}, {});
}
