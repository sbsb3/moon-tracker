// The DrumSynth. The expected samples are those of SunVox 2.1.4d; see docs/drum-synth.md.

#include "modules/registry.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

using namespace tracker::modules;

namespace {

constexpr std::size_t volume = 0;
constexpr std::size_t polyphony = 2;
constexpr std::size_t bass_volume = 3;
constexpr std::size_t bass_length = 6;
constexpr std::size_t hihat_length = 8;
constexpr std::size_t snare_length = 11;

Event hit(std::int32_t note, std::uint32_t offset = 0, NoteId id = 1) {
    return {.type = EventType::note_on,
            .offset = offset,
            .value = pitch_base - note * 256,
            .velocity = max_velocity,
            .note = id};
}

/// The left channel of one block.
std::vector<float> play(const std::vector<Event>& events, std::uint32_t frames,
                        const std::vector<std::pair<std::size_t, std::int32_t>>& settings = {},
                        std::uint32_t rate = 44100) {
    const auto module = create_from_sunvox_type("DrumSynth");
    REQUIRE(module);
    for (const auto& [index, value] : settings) {
        module->set_controller(index, value);
    }
    module->prepare({.sample_rate = rate, .max_frames = frames, .noise = nullptr});
    std::vector<float> left(frames);
    std::vector<float> right(frames);
    static_cast<void>(module->process(
        {.frames = frames, .outputs = {left.data(), right.data()}, .events = events}));
    return left;
}

std::size_t length(const std::vector<float>& sound) {
    const auto last = std::find_if(sound.rbegin(), sound.rend(),
                                   [](float value) { return std::fabs(value) > 1.0e-5F; });
    return static_cast<std::size_t>(sound.rend() - last);
}

std::int32_t in_int16(float value) { return static_cast<std::int32_t>(std::lround(value * 32768)); }

} // namespace

TEST_CASE("the bass drums start as SunVox's, sample for sample") {
    struct Expected {
        std::int32_t note;
        std::array<std::int32_t, 5> start;
    };
    for (const auto& expected : {
             Expected{0, {10000, 18104, 24146, 28318, 30992}},
             Expected{48, {32768, 36309, 18743, -3391, -20324}},
             Expected{72, {0, 4538, 4685, -1272, -10162}},
             Expected{84, {32768, 36267, 18507, -3869, -20943}},
             Expected{96, {32768, 34606, 16812, -3338, -17109}},
         }) {
        CAPTURE(expected.note);
        const auto sound = play({hit(expected.note)}, 16, {{bass_volume, 256}});
        for (std::size_t i = 0; i < expected.start.size(); ++i) {
            CAPTURE(i);
            CHECK(std::abs(in_int16(sound[i]) - expected.start[i]) <= 2);
        }
    }
}

// The sweeps round a little differently, so the difference grows with time: up to 3 % of full
// scale here.
TEST_CASE("the bass drums stay close to SunVox's") {
    struct Expected {
        std::int32_t note;
        std::array<std::int32_t, 3> later; ///< Frames 100, 500 and 1000.
    };
    for (const auto& expected : {
             Expected{0, {-1009, -22702, -20288}},
             Expected{48, {-23143, -38370, -35545}},
             Expected{60, {-23157, -38300, -34718}},
             Expected{72, {-23170, -38229, -33813}},
             Expected{84, {23956, -38533, -19417}},
             Expected{96, {14958, -22494, -10348}},
             Expected{108, {1897, -17332, -9328}},
         }) {
        CAPTURE(expected.note);
        const auto sound = play({hit(expected.note)}, 1024, {{bass_volume, 256}});
        CHECK(std::abs(in_int16(sound[100]) - expected.later[0]) < 1000);
        CHECK(std::abs(in_int16(sound[500]) - expected.later[1]) < 1000);
        CHECK(std::abs(in_int16(sound[1000]) - expected.later[2]) < 1000);
    }
}

TEST_CASE("drums last as long as SunVox's") {
    const auto frames = [](std::int32_t note,
                           const std::vector<std::pair<std::size_t, std::int32_t>>& settings = {}) {
        return static_cast<double>(length(play({hit(note)}, 80000, settings)));
    };
    // Bass drums: the click and the body.
    CHECK(frames(48) == doctest::Approx(6009).epsilon(0.002));
    CHECK(frames(51) == doctest::Approx(6409).epsilon(0.002));
    CHECK(frames(60) == doctest::Approx(4509).epsilon(0.002));
    CHECK(frames(48, {{bass_length, 16}}) == doctest::Approx(1509).epsilon(0.002));
    // Hi-hats: the third is a quarter of the second.
    CHECK(frames(52) == doctest::Approx(17500).epsilon(0.002));
    CHECK(frames(54) == doctest::Approx(4380).epsilon(0.002));
    CHECK(frames(52, {{hihat_length, 16}}) == doctest::Approx(4378).epsilon(0.002));
    // Snare drums.
    CHECK(frames(7) == doctest::Approx(18998).epsilon(0.002));
    CHECK(frames(55) == doctest::Approx(17502).epsilon(0.002));
    CHECK(frames(55, {{snare_length, 16}}) == doctest::Approx(4378).epsilon(0.002));
    CHECK(frames(55, {{snare_length, 0}}) < 4.0);
}

TEST_CASE("the drums of a higher rate are those of 44100 Hz") {
    for (const std::int32_t note : {48, 52, 56, 57, 58}) {
        CAPTURE(note);
        const auto plain = play({hit(note)}, 2000);
        const auto doubled = play({hit(note)}, 4000, {}, 88200);
        bool same = true;
        for (std::size_t i = 0; i < plain.size(); ++i) {
            same = same && plain[i] == doubled[2 * i];
        }
        CHECK(same);
    }
}

TEST_CASE("a hit always sounds the same, and each drum of its own") {
    const auto snare = play({hit(58)}, 1000);
    CHECK(play({hit(58)}, 1000) == snare);
    for (const std::int32_t other : {55, 56, 57, 59}) {
        CAPTURE(other);
        CHECK(play({hit(other)}, 1000) != snare);
    }
    // Notes above the tenth octave play the highest drum.
    CHECK(play({hit(125)}, 1000) == play({hit(119)}, 1000));
}

TEST_CASE("drums ignore note off, and share the polyphony") {
    const auto one = play({hit(48)}, 4000);
    CHECK(play({hit(48), {.type = EventType::note_off, .offset = 1000, .note = 1}}, 4000) == one);

    const auto second = play({hit(64, 1000, 2)}, 4000);
    const auto both = play({hit(48), hit(64, 1000, 2)}, 4000);
    CHECK(both[2000] == doctest::Approx(one[2000] + second[2000]));
    // With one voice, the second drum takes the place of the first.
    const auto alone = play({hit(48), hit(64, 1000, 2)}, 4000, {{polyphony, 1}});
    CHECK(alone[2000] == second[2000]);
}

TEST_CASE("only volume and panning reach a sounding drum") {
    const auto plain = play({hit(48)}, 4000);
    const auto change = [](std::size_t controller, std::int32_t value) {
        return Event{.type = EventType::controller,
                     .controller = static_cast<std::uint16_t>(controller),
                     .offset = 1000,
                     .value = value};
    };
    CHECK(play({hit(48), change(bass_volume, 0)}, 4000) == plain);
    CHECK(play({hit(48), change(bass_length, 16)}, 4000) == plain);
    const auto quieter = play({hit(48), change(volume, 128)}, 4000);
    CHECK(quieter[500] == plain[500]);
    CHECK(quieter[2000] == doctest::Approx(plain[2000] / 2));
}

TEST_CASE("at 48000 Hz, a cubic curve joins the frames of a drum, as in SunVox") {
    struct Expected {
        std::int32_t note;
        std::array<double, 10> start;
    };
    for (const auto& expected : {
             Expected{48,
                      {25600, 28776.36, 17258.85, 1362.87, -12134.63, -20998.08, -25794.07,
                       -27987.04, -28697.22, -28726.58}},
             Expected{84,
                      {25600, 28750.38, 17102.55, 1030.86, -12594.03, -21487.65, -26230.06,
                       -28344.93, -29051.91, -29171.21}},
         }) {
        CAPTURE(expected.note);
        constexpr std::uint32_t frames = 3000;
        const auto sound = play({hit(expected.note)}, frames, {}, 48000);
        for (std::size_t i = 0; i < expected.start.size(); ++i) {
            CAPTURE(i);
            CHECK(std::abs(sound[i] * 32768.0 - expected.start[i]) < 2.0);
        }
        // Later, a drum itself differs more from SunVox's, at 44100 Hz too. So this follows the
        // curve through our own frames, whose step has 16 fractional bits.
        const auto original = play({hit(expected.note)}, frames, {}, 44100);
        constexpr std::uint64_t step = 44100ULL * 65536 / 48000;
        double largest = 0;
        for (std::uint64_t i = 2; i < frames; ++i) {
            const auto place = static_cast<std::size_t>(i * step >> 16U);
            const double part = static_cast<double>(i * step & 0xFFFFU) / 65536.0;
            const double p0 = original[place - 1];
            const double p1 = original[place];
            const double p2 = original[place + 1];
            const double p3 = original[place + 2];
            const double curve =
                p1 +
                0.5 * part *
                    (p2 - p0 +
                     part * (2 * p0 - 5 * p1 + 4 * p2 - p3 + part * (3 * (p1 - p2) + p3 - p0)));
            largest = std::max(largest, std::abs(curve - static_cast<double>(sound[i])));
        }
        CHECK(largest < 1.0e-5);
    }
}
