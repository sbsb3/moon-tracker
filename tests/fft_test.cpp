// The expected figures are from SunVox 2.1.4d; see docs/fft.md.

#include "modules/registry.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <ostream> // doctest prints strings with it.
#include <utility>
#include <vector>

using namespace tracker::modules;

namespace {

enum Controller : std::size_t {
    rate,
    stereo,
    buffer,
    overlap,
    feedback,
    noise_reduction,
    phase_gain,
    all_pass,
    spread,
    random_phase,
    random_phase_lite,
    shift,
    deform1,
    deform2,
    high_pass,
    low_pass,
    volume
};

using Settings = std::vector<std::pair<std::size_t, std::int32_t>>;
using Sound = std::array<std::vector<float>, 2>;

/// Two sines on the left and one on the right.
Sound tones(std::size_t frames) {
    Sound result;
    for (std::size_t i = 0; i < frames; ++i) {
        const auto wave = [i](double cycles) {
            return std::sin(2.0 * std::numbers::pi * cycles * static_cast<double>(i));
        };
        result[0].push_back(static_cast<float>(0.4 * wave(0.031) + 0.2 * wave(0.17)));
        result[1].push_back(static_cast<float>(0.3 * wave(0.0523)));
    }
    return result;
}

Sound run(const Settings& settings, const Sound& input, const std::vector<Event>& events = {},
          std::uint64_t seed = 0) {
    const auto module = create_from_sunvox_type("FFT");
    REQUIRE(module);
    for (const auto& [index, value] : settings) {
        module->set_controller(index, value);
    }
    module->prepare({.sample_rate = 44100, .noise = nullptr, .seed = seed});
    const std::size_t frames = input[0].size();
    Sound output{std::vector<float>(frames), std::vector<float>(frames)};
    ProcessArgs args;
    args.frames = static_cast<std::uint32_t>(frames);
    args.inputs = {input[0].data(), input[1].data()};
    args.outputs = {output[0].data(), output[1].data()};
    args.events = events;
    CHECK(module->process(args) == 2);
    return output;
}

/// The level of a frequency, in cycles per frame.
double level_at(const std::vector<float>& sound, double cycles) {
    double real = 0.0;
    double imaginary = 0.0;
    const std::size_t half = sound.size() / 2;
    for (std::size_t i = half; i < sound.size(); ++i) {
        const double angle = 2.0 * std::numbers::pi * cycles * static_cast<double>(i);
        real += sound[i] * std::cos(angle);
        imaginary += sound[i] * std::sin(angle);
    }
    return 2.0 * std::hypot(real, imaginary) / static_cast<double>(sound.size() - half);
}

} // namespace

TEST_CASE("an FFT sounds like that of SunVox") {
    const auto input = tones(1200);
    const auto check = [&](const Settings& settings, std::array<double, 3> left,
                           std::array<double, 3> right, double tolerance = 0.00001) {
        CAPTURE(settings.back().first);
        const auto output = run(settings, input);
        std::size_t i = 0;
        for (const std::size_t frame : {300U, 555U, 1101U}) {
            CAPTURE(frame);
            CHECK(std::fabs(output[0][frame] - left[i]) < tolerance);
            CHECK(std::fabs(output[1][frame] - right[i]) < tolerance);
            ++i;
        }
    };
    const auto mono = [&](const Settings& settings, std::array<double, 3> both,
                          double tolerance = 0.00001) { check(settings, both, both, tolerance); };
    mono({{buffer, 0}}, {0.491222, 0.421176, 0.500444});
    check({{buffer, 0}, {stereo, 1}, {overlap, 0}, {volume, 16384}}, {0.251503, 0.215427, 0.256417},
          {0.125216, -0.135442, 0.149343});
    mono({{buffer, 0}, {overlap, 2}, {low_pass, 9000}}, {0.360585, 0.387004, 0.314104});
    mono({{buffer, 1}, {overlap, 0}, {high_pass, 3000}, {low_pass, 20000}},
         {0.2019, -0.110152, 0.112589});
    // The other way round, the filters take away what is between them.
    mono({{buffer, 1}, {high_pass, 9000}, {low_pass, 3000}}, {0.552138, 0.288649, 0.45221});
    mono({{buffer, 0}, {overlap, 2}, {feedback, 16384}}, {0.392687, 0.219794, 0.336332});
    mono({{buffer, 1}, {noise_reduction, 3000}}, {0.51436, 0.31531, 0.423113});
    mono({{buffer, 0}, {phase_gain, 8000}}, {0.110324, 0.213549, -0.0788527});
    mono({{buffer, 0}, {all_pass, 5000}}, {0.272016, 0.145125, 0.440628});
    mono({{buffer, 0}, {overlap, 2}, {shift, 4396}}, {0.360919, 0.337342, 0.314967});
    mono({{buffer, 0}, {shift, 3796}}, {-0.195189, 0.141679, -0.125311});
    // It multiplies the phases, and with them the rounding of SunVox.
    mono({{buffer, 0}, {deform1, 3000}}, {-0.0247329, -0.0256022, -0.190454}, 0.0002);
    mono({{buffer, 0}, {deform2, 16384}}, {1.16382, 0.865512, 1.31175});
    mono({{rate, 3}, {buffer, 0}, {low_pass, 20000}}, {0.123736, -0.10009, -0.262934});
    mono({{rate, 1}, {buffer, 0}, {overlap, 0}}, {-0.322298, -0.378571, -0.515975});
}

TEST_CASE("an FFT that changes nothing only delays") {
    const auto input = tones(4000);
    for (std::int32_t size = 0; size <= 5; ++size) {
        CAPTURE(size);
        const auto output = run({{buffer, size}, {overlap, 0}, {stereo, 1}}, input);
        const std::size_t delay = std::size_t{64} << static_cast<unsigned>(size);
        double largest = 0.0;
        for (std::size_t c = 0; c < 2; ++c) {
            for (std::size_t i = 0; i < output[c].size(); ++i) {
                const double expected = i < delay ? 0.0 : input[c][i - delay];
                largest = std::max(largest, std::fabs(output[c][i] - expected));
            }
        }
        CHECK(largest < 0.000001);
    }
}

TEST_CASE("an FFT shifts every frequency by the same distance") {
    // 1024 samples have 512 places, and 512 of the controller are 64 of them.
    const auto input = tones(20000);
    for (const std::int32_t places : {64, -8}) {
        CAPTURE(places);
        const auto output = run({{overlap, 2}, {shift, 4096 + places * 8}}, input)[0];
        CHECK(level_at(output, 0.031 + places / 1024.0) == doctest::Approx(0.4).epsilon(0.02));
        CHECK(level_at(output, 0.17 + places / 1024.0) == doctest::Approx(0.2).epsilon(0.02));
        CHECK(level_at(output, 0.031) < 0.01);
    }
}

TEST_CASE("the random settings of an FFT follow its seed") {
    const auto input = tones(6000);
    for (const std::size_t which : {spread, random_phase, random_phase_lite}) {
        CAPTURE(which);
        const Settings settings{{buffer, 2}, {which, 20000}};
        const auto first = run(settings, input, {}, 1);
        CHECK(first == run(settings, input, {}, 1));
        CHECK(first != run(settings, input, {}, 2));
        // They move the sound about, but add nothing to it.
        double energy = 0.0;
        for (const float value : first[0]) {
            energy += value * value;
        }
        CHECK(std::sqrt(energy / 6000.0) > 0.15);
        CHECK(std::sqrt(energy / 6000.0) < 0.45);
    }
}

TEST_CASE("feedback of an FFT ends") {
    // Not even with the most feedback does it grow, and stopping the module ends it.
    Sound input = tones(1000);
    for (auto& channel : input) {
        channel.resize(30000);
    }
    const Settings settings{{buffer, 1}, {overlap, 0}, {feedback, 32768}, {deform2, 32768}};
    Event stop;
    stop.type = EventType::stop;
    stop.offset = 20000;
    const auto output = run(settings, input, {stop});
    const auto loudest = [&](std::size_t first, std::size_t last) {
        double result = 0.0;
        for (std::size_t i = first; i < last; ++i) {
            result = std::max(result, std::fabs(static_cast<double>(output[0][i])));
        }
        return result;
    };
    CHECK(loudest(15000, 20000) > 0.1);
    CHECK(loudest(15000, 20000) < 64.0);
    CHECK(loudest(20000, 30000) == 0.0);
}
