// The Analog Generator. The expected numbers are those of SunVox 2.1.4d, with the settings named;
// see docs/analog-generator.md.

#include "modules/analog_generator.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

using namespace tracker::modules;

namespace {

using Settings = std::vector<std::pair<AnalogGenerator::Controller, std::int32_t>>;

struct Note {
    std::int32_t key = 0; ///< Zero-based; 0 is 16.33 Hz.
    std::int32_t velocity = max_velocity;
    std::int32_t off = -1; ///< Frame of the note off, if there is one.
};

/// The left channel of one note at volume 256 and 44100 Hz, without smoothing.
std::vector<float> play(const Settings& settings, std::uint32_t frames, Note note = {}) {
    AnalogGenerator module;
    module.set_controller(AnalogGenerator::volume, 256);
    for (const auto& [index, value] : settings) {
        module.set_controller(index, value);
    }
    module.prepare({.sample_rate = 44100, .max_frames = frames, .noise = nullptr});
    std::vector<Event> events{{.type = EventType::note_on,
                               .value = pitch_base - note.key * 256,
                               .velocity = note.velocity,
                               .note = 1,
                               .key = note.key}};
    if (note.off >= 0) {
        events.push_back({.type = EventType::note_off,
                          .offset = static_cast<std::uint32_t>(note.off),
                          .note = 1});
    }
    std::vector<float> left(frames);
    std::vector<float> right(frames);
    const auto channels = module.process(
        {.frames = frames, .outputs = {left.data(), right.data()}, .events = events});
    CHECK(channels == 2);
    return left;
}

float largest(const std::vector<float>& samples) {
    float result = 0.0F;
    for (const float sample : samples) {
        result = std::max(result, std::fabs(sample));
    }
    return result;
}

/// A square at the lowest note is 1 for more than a thousand frames, which shows the envelope.
const std::pair<AnalogGenerator::Controller, std::int32_t> square_shape{AnalogGenerator::waveform,
                                                                        AnalogGenerator::square};
const std::pair<AnalogGenerator::Controller, std::int32_t> linear{
    AnalogGenerator::exponential_envelope, 0};

} // namespace

TEST_CASE("an Analog Generator's envelope has SunVox's speeds") {
    // Attack 0 takes 68 frames, and each step is 484 / 32768.
    auto output = play({square_shape, linear}, 200);
    CHECK(output[0] == 0.0F);
    CHECK(output[10] == doctest::Approx(4840.0 / 32768.0));
    CHECK(output[68] == doctest::Approx(1.0));
    // Attack 64 takes 910 frames.
    output = play({square_shape, linear, {AnalogGenerator::attack, 64}}, 1000);
    CHECK(output[500] == doctest::Approx(500.0 * 36.0 / 32768.0));
    CHECK(output[909] < 1.0F);
    CHECK(output[911] == doctest::Approx(1.0));
    // The exponential envelope is the square of the linear one.
    output = play({square_shape, {AnalogGenerator::attack, 64}}, 1000);
    CHECK(output[500] == doctest::Approx(std::pow(500.0 * 36.0 / 32768.0, 2.0)));
}

TEST_CASE("an Analog Generator with true zero starts and stops at once") {
    const auto output = play({square_shape, {AnalogGenerator::true_zero, 1}}, 200, {.off = 100});
    CHECK(output[0] == doctest::Approx(1.0));
    CHECK(output[99] == doctest::Approx(1.0));
    CHECK(output[100] == 0.0F);
}

TEST_CASE("an Analog Generator fades out high notes") {
    const Settings at_once{square_shape, {AnalogGenerator::true_zero, 1}};
    CHECK(largest(play(at_once, 500, {.key = 78})) == doctest::Approx(1.0));
    CHECK(largest(play(at_once, 500, {.key = 84})) == doctest::Approx(231.0 / 256.0));
    CHECK(largest(play(at_once, 500, {.key = 96})) == doctest::Approx(137.0 / 256.0));
}

TEST_CASE("an Analog Generator's filter gives SunVox's step response") {
    Settings settings{square_shape,
                      {AnalogGenerator::true_zero, 1},
                      {AnalogGenerator::filter, 1},
                      {AnalogGenerator::filter_frequency, 1000},
                      {AnalogGenerator::filter_exponential, 0}};
    auto output = play(settings, 8);
    CHECK(output[0] == 0.0F);
    CHECK(output[1] == doctest::Approx(0.00984).epsilon(0.01));
    CHECK(output[7] == doctest::Approx(0.30527).epsilon(0.01));
    // High-pass.
    settings.emplace_back(AnalogGenerator::filter, 2);
    output = play(settings, 8);
    CHECK(output[0] == doctest::Approx(0.5).epsilon(0.001));
    CHECK(output[1] == doctest::Approx(0.83606).epsilon(0.01));
}

TEST_CASE("an Analog Generator's second oscillator is added at full level") {
    const auto output = play(
        {square_shape, {AnalogGenerator::true_zero, 1}, {AnalogGenerator::always_osc2, 1}}, 100);
    CHECK(output[50] == doctest::Approx(2.0));
}

TEST_CASE("an Analog Generator's duty cycle keeps the average at zero") {
    const auto output = play(
        {square_shape, {AnalogGenerator::true_zero, 1}, {AnalogGenerator::duty_cycle, 128}}, 500);
    CHECK(output[100] == doctest::Approx(1.75));
    CHECK(output[400] == doctest::Approx(-0.25));
}

TEST_CASE("an offset sets the phase of an Analog Generator") {
    // A cycle of a square at the lowest note is 2700 frames. The second half is negative.
    const auto sound = [](std::int32_t wave, Event offset) {
        AnalogGenerator module;
        module.set_controller(AnalogGenerator::volume, 256);
        module.set_controller(AnalogGenerator::waveform, wave);
        module.set_controller(AnalogGenerator::true_zero, 1);
        module.prepare({.sample_rate = 44100, .max_frames = 2000, .noise = nullptr});
        const std::array events{Event{.type = EventType::note_on,
                                      .value = pitch_base,
                                      .velocity = max_velocity,
                                      .note = 1},
                                offset};
        std::vector<float> left(2000);
        std::vector<float> right(2000);
        static_cast<void>(module.process(
            {.frames = 2000, .outputs = {left.data(), right.data()}, .events = events}));
        return left;
    };
    const auto to = [](std::int32_t value, NoteId note = 1) {
        return Event{.type = EventType::relative_offset, .value = value, .note = note};
    };
    const auto plain = sound(AnalogGenerator::square, to(0));
    CHECK(plain[100] == doctest::Approx(1.0));
    CHECK(sound(AnalogGenerator::square, to(0x4000))[100] == doctest::Approx(-1.0));
    CHECK((sound(AnalogGenerator::square, to(0x8000)) == plain));
    CHECK((sound(AnalogGenerator::square, to(0x4000, 2)) == plain)); // Another note.
    const Event frames{.type = EventType::sample_offset, .value = 0x40 * 256, .note = 1};
    CHECK((sound(AnalogGenerator::square, frames) == sound(AnalogGenerator::square, to(0x4000))));
    // Half of a saw's own cycle, which is half as long: 675 frames.
    const auto saw = sound(AnalogGenerator::saw, to(0));
    CHECK(sound(AnalogGenerator::saw, to(0x4000))[100] == doctest::Approx(saw[775]).epsilon(0.01));
}
