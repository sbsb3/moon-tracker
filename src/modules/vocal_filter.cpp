// Ported from the SunVox 1.3b engine, psynth/psynths_vocal_filter.cpp.
// Copyright (C) 2002 - 2008 Alex Zolotov <nightradio@gmail.com>
// BSD-3-Clause; see THIRD_PARTY_NOTICES.md for the notice and PROVENANCE.md for the changes.

#include "modules/vocal_filter.h"

#include <algorithm>
#include <cmath>

namespace tracker::modules {

namespace {

constexpr std::size_t formant_count = 5;
constexpr std::size_t vowel_count = 5;
constexpr std::size_t character_count = 4;

struct Band {
    std::int32_t frequency; ///< Hz.
    std::int32_t width;     ///< Hz.
    std::int32_t level;     ///< 0 to 256.
};

using Vowel = std::array<Band, formant_count>;

constexpr std::array<std::array<Vowel, vowel_count>, character_count> characters{{
    // Soprano
    {{
        {{{800, 80, 256}, {1150, 90, 128}, {2900, 120, 6}, {3900, 130, 25}, {4950, 140, 0}}}, // a
        {{{350, 60, 256}, {2000, 100, 25}, {2800, 120, 45}, {3600, 150, 2}, {4950, 200, 0}}}, // e
        {{{270, 60, 256}, {2140, 90, 64}, {2950, 100, 12}, {3900, 120, 12}, {4950, 120, 1}}}, // i
        {{{450, 70, 256}, {800, 80, 72}, {2830, 100, 20}, {3800, 130, 20}, {4950, 135, 0}}},  // o
        {{{325, 50, 256}, {700, 60, 40}, {2700, 170, 4}, {3800, 180, 2}, {4950, 200, 0}}},    // u
    }},
    // Alto
    {{
        {{{800, 80, 256}, {1150, 90, 161}, {2800, 120, 25}, {3500, 130, 4}, {4950, 140, 0}}}, // a
        {{{400, 60, 256}, {1600, 80, 16}, {2700, 120, 8}, {3300, 150, 4}, {4950, 200, 0}}},   // e
        {{{350, 50, 256}, {1700, 100, 25}, {2700, 120, 8}, {3700, 150, 4}, {4950, 200, 0}}},  // i
        {{{450, 70, 256}, {800, 80, 90}, {2830, 100, 40}, {3500, 130, 10}, {4950, 135, 0}}},  // o
        {{{325, 50, 256}, {700, 60, 64}, {2530, 170, 8}, {3500, 180, 2}, {4950, 200, 0}}},    // u
    }},
    // Tenor
    {{
        {{{650, 80, 256},
          {1080, 90, 128},
          {2650, 120, 114},
          {2900, 130, 101},
          {3250, 140, 20}}},                                                                   // a
        {{{400, 70, 256}, {1700, 80, 51}, {2600, 100, 64}, {3200, 120, 51}, {3580, 120, 25}}}, // e
        {{{290, 40, 256}, {1870, 90, 45}, {2800, 100, 32}, {3250, 120, 25}, {3540, 120, 8}}},  // i
        {{{400, 40, 256}, {800, 80, 80}, {2600, 100, 64}, {2800, 120, 64}, {3000, 120, 12}}},  // o
        {{{350, 40, 256}, {600, 60, 25}, {2700, 100, 36}, {2900, 120, 51}, {3300, 120, 12}}},  // u
    }},
    // Bass
    {{
        {{{600, 60, 256}, {1040, 70, 114}, {2250, 110, 90}, {2450, 120, 90}, {2750, 130, 25}}}, // a
        {{{400, 40, 256}, {1620, 80, 64}, {2400, 100, 90}, {2800, 120, 64}, {3100, 120, 32}}},  // e
        {{{250, 60, 256}, {1750, 90, 8}, {2600, 100, 40}, {3050, 120, 20}, {3340, 120, 10}}},   // i
        {{{400, 40, 256}, {750, 80, 72}, {2400, 100, 22}, {2600, 120, 25}, {2900, 120, 2}}},    // o
        {{{350, 40, 256}, {600, 80, 25}, {2400, 100, 6}, {2675, 120, 10}, {2950, 120, 4}}},     // u
    }},
}};

[[nodiscard]] constexpr std::int32_t blend(std::int32_t from, std::int32_t to,
                                           std::int32_t position) noexcept {
    return (from * (256 - position) + to * position) / 256;
}

/// Random frequencies in Hz beyond these are mirrored at them.
constexpr std::int32_t lowest_random = 100;
constexpr std::int32_t highest_random = 8000;

/// From 0 to 32767: the first number that the original's generator gives for a seed.
[[nodiscard]] constexpr std::int32_t random_number(std::uint32_t seed) noexcept {
    return static_cast<std::int32_t>((seed * 1103515245U + 12345U) >> 16U & 0x7FFFU);
}

} // namespace

constinit const std::array<ControllerInfo, VocalFilter::controller_count>
    VocalFilter::controller_info{{
        {"volume", "Volume", "", 0, 512, 256, Scaling::level, Scope::module, 1},
        {"bandwidth", "Bandwidth", "Hz", 0, 256, 128, Scaling::level, Scope::module, 2},
        {"amplitude_add", "Amp. add", "", 0, 256, 128, Scaling::level, Scope::module, 3},
        {"formants", "Formants", "", 1, 5, 5, Scaling::numeric, Scope::module, 4},
        {"vowel", "Vowel (a,e,i,o,u)", "", 0, 256, 0, Scaling::level, Scope::module, 5},
        {"character", "Character", "", 0, 3, 0, Scaling::numeric, Scope::module, 6},
        {"mono", "Mono", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 7},
        {"random_frequency", "Random frequency", "", 0, 1024, 0, Scaling::level, Scope::module, 8},
        {"random_seed", "Random seed", "", 0, 32768, 0, Scaling::level, Scope::module, 9},
        {"vowel_1", "Vowel 1", "a/e/i/o/u", 0, 4, 0, Scaling::numeric, Scope::module, 10},
        {"vowel_2", "Vowel 2", "a/e/i/o/u", 0, 4, 1, Scaling::numeric, Scope::module, 11},
        {"vowel_3", "Vowel 3", "a/e/i/o/u", 0, 4, 2, Scaling::numeric, Scope::module, 12},
        {"vowel_4", "Vowel 4", "a/e/i/o/u", 0, 4, 3, Scaling::numeric, Scope::module, 13},
        {"vowel_5", "Vowel 5", "a/e/i/o/u", 0, 4, 4, Scaling::numeric, Scope::module, 14},
    }};

void VocalFilter::prepare(const PrepareInfo& info) {
    info_ = info;
    static_cast<void>(begin_again());
}

bool VocalFilter::begin_again() noexcept {
    formants_ = {};
    update_formants(0);
    return true;
}

unsigned VocalFilter::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [this](const Segment& segment) { render(segment); });
    return 2;
}

void VocalFilter::handle(const Event& event) noexcept {
    if (event.type == EventType::controller) {
        set_controller(event.controller, event.value);
        update_formants(info_.smoothing_frames);
    } else if (event.type == EventType::stop) {
        for (auto& formant : formants_) {
            formant.states = {};
        }
    }
}

void VocalFilter::update_formants(std::uint32_t ramp_frames) noexcept {
    // Four steps between vowels, each with 256 positions.
    const std::int32_t position = std::min(values_[vowel], 255) * 4;
    const auto& vowels = characters[static_cast<std::size_t>(values_[character])];
    const auto index = static_cast<std::size_t>(position / 256);
    const auto rate = static_cast<std::int32_t>(info_.sample_rate);
    // The random frequency of a formant.
    const auto moved = [&](std::int32_t frequency, std::size_t vowel_number, std::size_t formant) {
        const auto seed = static_cast<std::uint32_t>(values_[random_seed] + values_[character]);
        const auto place = static_cast<std::uint32_t>(vowel_number * 15 + formant);
        const std::int32_t random = random_number(seed * 32768 + place) - 16384;
        const std::int32_t result = frequency + random * values_[random_frequency] / 4096;
        return result < lowest_random    ? 2 * lowest_random - result
               : result > highest_random ? 2 * highest_random - result
                                         : result;
    };
    for (std::size_t i = 0; i < formant_count; ++i) {
        auto& formant = formants_[i];
        const auto from_vowel = static_cast<std::size_t>(values_[vowel_1 + index]);
        const auto to_vowel = static_cast<std::size_t>(values_[vowel_1 + index + 1]);
        const Band& from = vowels[from_vowel][i];
        const Band& to = vowels[to_vowel][i];
        const auto between = [&](std::int32_t Band::* part) {
            return blend(from.*part, to.*part, position & 255);
        };
        const std::int32_t frequency = blend(moved(from.frequency, from_vowel, i),
                                             moved(to.frequency, to_vowel, i), position & 255);
        const bool heard = static_cast<std::int32_t>(i) < values_[formants] && frequency * 2 < rate;
        const std::int32_t level = std::min(between(&Band::level) + values_[amplitude_add], 256);
        formant.gain.set(heard ? level * values_[volume] / 256 : 0, ramp_frames);
        if (frequency * 2 >= rate) {
            continue; // Above half the rate, the filter would be unstable.
        }

        // A band-pass filter with a peak of 0 dB. The functions are evaluated in double, because
        // their float versions differ between compilers.
        const float angle =
            2 * 3.141592F * (static_cast<float>(frequency) / static_cast<float>(rate));
        const auto cosine = static_cast<float>(std::cos(static_cast<double>(angle)));
        const auto sine = static_cast<float>(std::sin(static_cast<double>(angle)));
        const std::int32_t width =
            std::clamp(between(&Band::width) * values_[bandwidth] / 128, 1, rate / 2);
        const float quality = static_cast<float>(frequency) / static_cast<float>(width);
        const float alpha = sine / (2 * quality);
        const float a0 = 1 + alpha;
        formant.b0 = alpha / a0;
        formant.b2 = -alpha / a0;
        formant.a1 = -2 * cosine / a0;
        formant.a2 = (1 - alpha) / a0;
    }
}

void VocalFilter::render(const Segment& segment) noexcept {
    const bool one_channel = values_[mono] != 0;
    const std::size_t channels = one_channel ? 1 : max_channels;
    for (std::size_t c = 0; c < channels; ++c) {
        std::fill_n(segment.outputs[c], segment.frames, 0.0F);
    }
    for (auto& formant : formants_) {
        // A silent formant stands still.
        for (std::uint32_t i = 0; i < segment.frames && !formant.gain.off(); ++i) {
            const float gain = formant.gain.next();
            for (std::size_t c = 0; c < channels; ++c) {
                auto& state = formant.states[c];
                const float input = segment.inputs[c][i];
                const float value =
                    without_denormals(formant.b0 * input + formant.b2 * state.x2 -
                                      formant.a1 * state.y1 - formant.a2 * state.y2);
                state.x2 = state.x1;
                state.x1 = input;
                state.y2 = state.y1;
                state.y1 = value;
                segment.outputs[c][i] += value * (gain / 256.0F);
            }
        }
        if (one_channel) {
            formant.states[1] = formant.states[0]; // So that stereo can go on without a jump.
        }
    }
    if (one_channel) {
        std::copy_n(segment.outputs[0], segment.frames, segment.outputs[1]);
    }
}

} // namespace tracker::modules
