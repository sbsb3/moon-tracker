// The Distortion against SunVox 2.1.4d, whose figures these are; docs/effect-modules.md says how
// they were measured.

#include "engine/module_factory.h"
#include "modules/module.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <utility>
#include <vector>

using namespace tracker::modules;

namespace {

enum : std::size_t { volume, type, power, bit_depth, frequency, noise };

using Settings = std::vector<std::pair<std::size_t, std::int32_t>>;
using Stereo = std::array<std::vector<float>, 2>;

std::unique_ptr<Module> make(const Settings& settings, std::uint32_t rate = 44100) {
    auto module = tracker::engine::create_module("Distortion");
    REQUIRE(module);
    for (const auto& [number, value] : settings) {
        module->set_controller(number, value);
    }
    module->prepare(
        {.sample_rate = rate, .max_frames = 65536, .smoothing_frames = 0, .noise = nullptr});
    return module;
}

Stereo run(Module& module, const std::vector<float>& input, std::span<const Event> events = {}) {
    Stereo output{std::vector<float>(input.size()), std::vector<float>(input.size())};
    static_cast<void>(module.process({.frames = static_cast<std::uint32_t>(input.size()),
                                      .timing = {},
                                      .inputs = {input.data(), input.data()},
                                      .outputs = {output[0].data(), output[1].data()},
                                      .events = events}));
    return output;
}

/// The frames where the output changes, for an input that changes in each.
std::vector<std::size_t> renewals(Module& module, std::size_t frames,
                                  std::span<const Event> events = {}) {
    std::vector<float> ramp(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        ramp[i] = static_cast<float>(i + 1) / 4096.0F;
    }
    const auto output = run(module, ramp, events)[0];
    CHECK(output[0] == ramp[0]);
    std::vector<std::size_t> result;
    for (std::size_t i = 1; i < frames; ++i) {
        if (output[i] != output[i - 1]) {
            CHECK(output[i] == ramp[i]);
            result.push_back(i);
        }
    }
    return result;
}

} // namespace

TEST_CASE("the types of the Distortion are those of SunVox") {
    const std::vector<float> input{0.1F, 0.6F, 1.3F, -0.35F, -0.9F, -2.6F};
    constexpr std::array<std::array<double, 6>, 11> expected{
        {{0.1641, 0.98462, 1.0, -0.57436, -1.0, -1.0},
         {0.1641, 0.98462, -0.13333, -0.57436, -0.52308, 1.0},
         {0.1641, 0.98462, 0.13333, -0.57436, -0.52308, -0.26667},
         {0.1641, 0.98462, -0.13333, -0.57436, -0.52308, -0.26667},
         {0.1641, 0.98462, 0.13333, -0.57436, -0.52308, 0.26667},
         {0.16409, 0.98459, 0.13333, -0.57437, 0.5231, -0.26666},
         {0.11934, 0.675, 1.1248, -0.40999, -0.9334, -1.19375},
         {0.09993, 0.58619, 1.16858, -0.34723, -0.85442, -1.78574},
         {0.19527, 0.74625, 1.18281, -0.53418, -0.93902, -1.975},
         {0.13755, 0.66571, 1.15678, -0.43729, -0.88991, -1.96797},
         {0.17254, 0.64136, 1.11981, -0.44115, -0.85414, -1.94073}}};
    for (std::size_t t = 0; t < expected.size(); ++t) {
        CAPTURE(t);
        const auto module = make({{type, static_cast<std::int32_t>(t)}, {power, 100}});
        const auto output = run(*module, input)[0];
        for (std::size_t i = 0; i < input.size(); ++i) {
            CAPTURE(i);
            // The first two types and "overflow" have steps of a 16 bit number, here or in SunVox.
            CHECK(std::abs(static_cast<double>(output[i]) - expected[t][i]) < 5.0e-5);
        }
    }
}

TEST_CASE("without power, no type of the Distortion changes the sound") {
    const std::vector<float> input{0.0F, 0.1F, -0.7F, 1.5F, -30.0F};
    for (std::int32_t t = 0; t <= 10; ++t) {
        CAPTURE(t);
        CHECK(run(*make({{type, t}}), input)[0] == input);
    }
}

TEST_CASE("the Distortion takes any input") {
    constexpr float infinity = std::numeric_limits<float>::infinity();
    const std::vector<float> input{
        std::numeric_limits<float>::quiet_NaN(), infinity, -infinity, 3.0e38F, -3.0e38F, 0.5F};
    for (std::int32_t t = 0; t <= 10; ++t) {
        for (const std::int32_t bits : {8, 16}) {
            CAPTURE(t);
            const auto output = run(*make({{type, t}, {power, 256}, {bit_depth, bits}}), input)[0];
            CHECK(std::isfinite(output[5])); // Nothing stays behind.
        }
    }
}

TEST_CASE("the Distortion holds samples as often as its frequency says") {
    CHECK(renewals(*make({{frequency, 6729}}), 60) ==
          std::vector<std::size_t>{6, 13, 19, 26, 32, 39, 45, 52, 58}); // As in SunVox.
    CHECK(renewals(*make({{frequency, 11025}}, 88200), 30) == std::vector<std::size_t>{7, 15, 23});
    // Never faster than the sound.
    CHECK(renewals(*make({{frequency, 30000}}, 8000), 10).size() == 9);
    // 0 is 1 Hz.
    CHECK(renewals(*make({{frequency, 0}}, 8000), 17000) == std::vector<std::size_t>{7999, 15999});
}

TEST_CASE("another frequency keeps the Distortion's place in the cycle") {
    // Half a cycle of 40 frames, then half a cycle of 10.
    const std::array events{
        Event{.type = EventType::controller, .controller = frequency, .offset = 20, .value = 4410}};
    CHECK(renewals(*make({{frequency, 1102}}, 44080), 40, events) ==
          std::vector<std::size_t>{24, 34});
}

TEST_CASE("the noise of the Distortion follows the level of the sound") {
    const std::vector<float> input(40000, 0.5F);
    for (const std::int32_t level : {64, 256}) {
        CAPTURE(level);
        const auto output = run(*make({{noise, level}}), input);
        const float depth = 0.5F * static_cast<float>(level) / 256.0F;
        double together = 0.0;
        double power_of_noise = 0.0;
        for (std::size_t i = 0; i < input.size(); ++i) {
            const float left = output[0][i] - 0.5F;
            const float right = output[1][i] - 0.5F;
            REQUIRE(std::abs(left) <= depth);
            REQUIRE(std::abs(right) <= depth);
            together += static_cast<double>(left * right);
            power_of_noise += static_cast<double>(left * left);
        }
        const double count = static_cast<double>(input.size());
        // SunVox: 0.0721 and 0.2884, which is that of evenly spread numbers.
        CHECK(std::abs(std::sqrt(power_of_noise / count) / static_cast<double>(depth) - 0.5774) <
              0.01);
        CHECK(std::abs(together / power_of_noise) < 0.03); // Another noise in each channel.
    }
    CHECK(run(*make({{noise, 256}}), std::vector<float>(100, 0.0F))[0] ==
          std::vector<float>(100, 0.0F));
}
