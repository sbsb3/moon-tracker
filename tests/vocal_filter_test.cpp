// The later settings of the Vocal filter against SunVox 2.1.4d, whose figures these are;
// docs/effect-modules.md says how they were measured.

#include "modules/vocal_filter.h"

#include <doctest/doctest.h>

#include <ostream> // doctest prints strings with it.

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

using namespace tracker::modules;

TEST_CASE("the Vocal filter's vowels and random frequencies sound like SunVox's") {
    struct Case {
        std::vector<std::pair<std::size_t, std::int32_t>> settings;
        std::array<double, 6> values; ///< In units of 16 bits.
    };
    using V = VocalFilter;
    const std::vector<Case> cases{
        {{{V::vowel, 100}, {V::vowel_1, 3}, {V::vowel_2, 0}, {V::vowel_3, 4}},
         {827.3, 418.43, 529.79, -863.7, 210.3, 2.62}},
        // The first formant is mirrored at 100 Hz.
        {{{V::random_frequency, 1024}, {V::random_seed, 1}},
         {835.67, 209.54, 25.98, -254.19, 151.03, -1.43}},
        {{{V::random_frequency, 300}, {V::random_seed, 32768}, {V::vowel, 200}, {V::character, 2}},
         {747.02, 773.15, -474.23, 467.3, -200.53, -8.94}},
        // The last formant is mirrored at 8000 Hz.
        {{{V::random_frequency, 1024},
          {V::random_seed, 28703},
          {V::vowel, 109},
          {V::character, 1},
          {V::vowel_1, 0},
          {V::vowel_2, 2},
          {V::vowel_3, 1}},
         {766.9, 111.56, 27.72, -12.52, 131.99, 4.17}},
    };
    constexpr std::array<std::size_t, 6> frames{0, 3, 10, 40, 150, 1000};
    constexpr std::uint32_t length = 1200;
    std::vector<float> impulse(length);
    impulse[0] = 1.0F;
    for (std::size_t n = 0; n < cases.size(); ++n) {
        CAPTURE(n);
        VocalFilter module;
        for (const auto& [number, value] : cases[n].settings) {
            module.set_controller(number, value);
        }
        module.prepare(
            {.sample_rate = 44100, .max_frames = length, .smoothing_frames = 0, .noise = nullptr});
        std::vector<float> left(length);
        std::vector<float> right(length);
        static_cast<void>(module.process({.frames = length,
                                          .inputs = {impulse.data(), impulse.data()},
                                          .outputs = {left.data(), right.data()},
                                          .events = {}}));
        for (std::size_t i = 0; i < frames.size(); ++i) {
            CAPTURE(frames[i]);
            CHECK(std::abs(static_cast<double>(left[frames[i]]) * 32768 - cases[n].values[i]) <
                  0.1);
        }
        CHECK(left == right);
    }
}
