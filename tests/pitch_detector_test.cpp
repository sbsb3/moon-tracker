// The expected notes are those that SunVox 2.1.4d sends; see docs/pitch-detector.md.

#include "modules/fourier.h"
#include "modules/registry.h"
#include "tests/event_recorder.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <ostream> // doctest prints strings with it.
#include <random>
#include <utility>
#include <vector>

using namespace tracker::modules;
using tracker::tests::EventRecorder;
using tracker::tests::SentEvent;

namespace {

enum Controller : std::size_t {
    algorithm,
    threshold,
    gain,
    microtones,
    finetune,
    filter_frequency,
    filter_rolloff,
    analysis_rate,
    buffer,
    overlap,
    sensitivity
};
enum Algorithm : std::int32_t { zero_crossing, autocorrelation, cepstrum, spectrum };

using Settings = std::vector<std::pair<std::size_t, std::int32_t>>;

std::vector<float> sine(double hertz, std::size_t frames, double level = 0.5, double rate = 44100) {
    std::vector<float> result(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        result[i] = static_cast<float>(
            level * std::sin(2.0 * std::numbers::pi * hertz * static_cast<double>(i) / rate));
    }
    return result;
}

std::vector<float> saw(double hertz, std::size_t frames) {
    std::vector<float> result(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        const double cycles = hertz * static_cast<double>(i) / 44100;
        result[i] = static_cast<float>(cycles - std::floor(cycles) - 0.5);
    }
    return result;
}

std::vector<SentEvent> detect(const Settings& settings, const std::vector<float>& input,
                              const std::vector<Event>& events = {}, std::uint32_t rate = 44100) {
    const auto module = create_from_sunvox_type("Pitch Detector");
    REQUIRE(module);
    for (const auto& [index, value] : settings) {
        module->set_controller(index, value);
    }
    module->prepare({.sample_rate = rate, .noise = nullptr});
    EventRecorder recorder;
    std::vector<float> unused(input.size());
    CHECK(module->process({.frames = static_cast<std::uint32_t>(input.size()),
                           .inputs = {input.data(), input.data()},
                           .outputs = {unused.data(), unused.data()},
                           .events = events,
                           .event_output = &recorder}) == 0);
    return recorder.sent;
}

/// The note, counted from 0.
double note_of(const SentEvent& sent) { return (pitch_base - sent.event.value) / 256.0; }

/// The pitch that sounds in the end, or -1.
double last_note(const std::vector<SentEvent>& sent) {
    double result = -1.0;
    for (const auto& event : sent) {
        if (event.event.type == EventType::note_on || event.event.type == EventType::pitch) {
            result = note_of(event);
        } else if (event.event.type == EventType::note_off) {
            result = -1.0;
        }
    }
    return result;
}

} // namespace

TEST_CASE("a Fourier transform finds its waves, and can be undone") {
    for (const std::size_t size : {std::size_t{2}, std::size_t{64}, std::size_t{4096}}) {
        Fourier fourier;
        fourier.prepare(size);
        std::mt19937 random(1);
        std::vector<Fourier::Complex> values(size);
        for (auto& value : values) {
            value = {static_cast<double>(random() % 1000), static_cast<double>(random() % 1000)};
        }
        auto changed = values;
        fourier.forward(changed);
        // One place, straight from the definition.
        const std::size_t place = size / 2 - size / 8;
        Fourier::Complex expected{};
        for (std::size_t i = 0; i < size; ++i) {
            expected += values[i] * std::polar(1.0, -2.0 * std::numbers::pi *
                                                        static_cast<double>(i * place % size) /
                                                        static_cast<double>(size));
        }
        CHECK(std::abs(changed[place] - expected) < 1.0e-6);
        fourier.backward(changed);
        double error = 0.0;
        for (std::size_t i = 0; i < size; ++i) {
            error = std::max(error, std::abs(changed[i] / static_cast<double>(size) - values[i]));
        }
        CHECK(error < 1.0e-9);
    }
}

TEST_CASE("the zero crossings give a note after the first whole period") {
    const Settings plain{{algorithm, zero_crossing}, {filter_frequency, 0}};
    auto sent = detect(plain, sine(440.0, 10000));
    REQUIRE_FALSE(sent.empty());
    CHECK(sent[0].event.type == EventType::note_on);
    CHECK(sent[0].event.offset == 201);
    CHECK(note_of(sent[0]) == doctest::Approx(57.019).epsilon(0.0002));
    CHECK(sent[0].event.velocity == 127);

    // An octave higher, the same note goes on with another pitch.
    auto input = sine(441.0, 10000);
    const auto higher = sine(882.0, 10000);
    input.insert(input.end(), higher.begin(), higher.end());
    sent = detect(plain, input);
    CHECK(std::ranges::count(sent, EventType::note_on,
                             [](const SentEvent& one) { return one.event.type; }) == 1);
    CHECK(last_note(sent) == doctest::Approx(69.055).epsilon(0.0002));

    // It ends 40 ms after the last crossing.
    input = sine(440.0, 10000);
    input.resize(20000);
    sent = detect(plain, input);
    CHECK(sent.back().event.type == EventType::note_off);
    CHECK(sent.back().event.offset > 11600);
    CHECK(sent.back().event.offset < 11800);

    // The filter turns down what is at its frequency to two thirds, for each 12 dB.
    for (const auto& [rolloff, velocity] : {std::pair{0, 170}, {1, 113}, {2, 75}, {3, 50}}) {
        sent = detect({{algorithm, zero_crossing}, {filter_rolloff, rolloff}},
                      sine(1000.0, 20000, 1.0));
        std::int32_t last = 0;
        for (const auto& one : sent) {
            last = one.event.velocity > 0 ? one.event.velocity : last;
        }
        CHECK(last == velocity);
    }
}

TEST_CASE("every algorithm finds the note of a saw") {
    for (const std::int32_t way : {zero_crossing, autocorrelation, cepstrum, spectrum}) {
        for (std::int32_t speed = 0; speed < 3; ++speed) {
            CAPTURE(way);
            CAPTURE(speed);
            const Settings settings{{algorithm, way}, {analysis_rate, speed}, {buffer, 3}};
            const auto sent = detect(settings, saw(321.8, 20000));
            REQUIRE_FALSE(sent.empty());
            CHECK(sent[0].event.type == EventType::note_on);
            CHECK(std::fabs(last_note(sent) - 51.605) < 0.1);
        }
    }
}

TEST_CASE("the settings change the note that is sent") {
    const auto end = [](Settings settings, double level = 0.5) {
        settings.insert(settings.begin(), {{analysis_rate, 2}, {filter_frequency, 0}});
        return detect(settings, sine(441.0, 9000, level));
    };
    CHECK(last_note(end({})) == doctest::Approx(57.055).epsilon(0.0002));
    CHECK(last_note(end({{finetune, 0}})) == doctest::Approx(58.055).epsilon(0.0002));
    CHECK(last_note(end({{finetune, 512}})) == doctest::Approx(56.055).epsilon(0.0002));
    CHECK(last_note(end({{microtones, 0}})) == 57.0);
    CHECK(last_note(end({{microtones, 0}, {finetune, 100}})) == 58.0);
    CHECK(last_note(end({{algorithm, spectrum}})) == doctest::Approx(57.055).epsilon(0.0003));
    // The level is the mean of the buffer, not its peak.
    CHECK(end({}, 0.0112).empty());
    CHECK_FALSE(end({}, 0.0116).empty());
    CHECK(end({}, 0.1).back().event.velocity == 18);
    CHECK(end({{gain, 1}}, 0.1).back().event.velocity == 36);
    CHECK(end({{gain, 256}}, 0.1).back().event.velocity == 256);
}

TEST_CASE("a note without a pitch goes on until it is silent") {
    // The second half is too low for the buffer.
    auto input = sine(441.0, 10000);
    const auto low = sine(50.0, 10000);
    input.insert(input.end(), low.begin(), low.end());
    const Settings settings{{analysis_rate, 2}, {buffer, 0}, {filter_frequency, 0}};
    CHECK(last_note(detect(settings, input)) > 0.0);
    input.resize(30000);
    const auto sent = detect(settings, input);
    CHECK(sent.back().event.type == EventType::note_off);
    CHECK(detect(settings, low).empty());
}

TEST_CASE("a Pitch Detector ends its note when it is stopped or listens in another way") {
    const Event stop{.type = EventType::stop, .offset = 5000};
    const Event silence{.type = EventType::all_notes_off, .offset = 5000};
    const Event change{
        .type = EventType::controller, .controller = algorithm, .offset = 5000, .value = cepstrum};
    for (const auto& event : {stop, silence, change}) {
        const auto sent = detect({}, sine(441.0, 5100), {event});
        REQUIRE_FALSE(sent.empty());
        CHECK(sent.back().event.type == EventType::note_off);
        CHECK(sent.back().event.offset == 5000);
    }
}

TEST_CASE("a Pitch Detector withstands bad input and extreme settings") {
    std::mt19937 random(5);
    std::vector<float> input(6000);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = i < 1000 ? 0.0F : static_cast<float>(random() % 2001) / 1000.0F - 1.0F;
    }
    input[3000] = 1.0e30F;
    for (const std::uint32_t rate : {8000U, 44100U, 192000U}) {
        for (std::int32_t way = 0; way < 4; ++way) {
            for (std::int32_t size = 0; size < 5; size += 4) {
                const auto sent = detect({{algorithm, way},
                                          {threshold, 0},
                                          {filter_frequency, 4000},
                                          {filter_rolloff, 3},
                                          {analysis_rate, 2},
                                          {buffer, size},
                                          {overlap, 100},
                                          {sensitivity, 100}},
                                         input, {}, rate);
                for (const auto& one : sent) {
                    CHECK(std::abs(one.event.value) <= pitch_base);
                    CHECK(one.event.velocity >= 0);
                    CHECK(one.event.velocity <= max_velocity);
                }
            }
        }
    }
}
