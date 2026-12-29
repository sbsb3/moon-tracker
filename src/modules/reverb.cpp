// Ported from the SunVox 1.3b engine, psynth/psynths_reverb.cpp.
// Copyright (C) 2002 - 2008 Alex Zolotov <nightradio@gmail.com>
// BSD-3-Clause; see THIRD_PARTY_NOTICES.md for the notice and PROVENANCE.md for the changes.
//
// The original is based on two works in the public domain: Freeverb by Jezar at Dreampoint, and a
// DC blocking filter by Robert Bristow-Johnson.
//
// The all-pass filter's modes, the room size and the random seed are written from the user manual
// and the output of SunVox 2.1.4d; see docs/effect-modules.md.

#include "modules/reverb.h"

#include <algorithm>

namespace tracker::modules {

namespace {

constexpr std::array<std::uint32_t, 8> comb_sizes{1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
constexpr std::array<std::uint32_t, 4> all_pass_sizes{556, 441, 341, 225};
constexpr std::uint32_t stereo_spread = 23; ///< Added to the sizes of the right channel.
constexpr std::uint32_t base_rate = 44100;  ///< The rate that the sizes are meant for.
constexpr float two_pi = 2 * 3.1415926535F;
constexpr float blocker_frequency = 5.0F;

constexpr std::uint32_t normal_room = 16;
constexpr std::uint32_t largest_room = 128;

enum AllPass : std::int32_t { no_all_pass, original_all_pass, even_all_pass };
enum Mode : std::int32_t { high_quality, high_quality_mono, low_quality, low_quality_mono };

[[nodiscard]] constexpr bool is_mono(std::int32_t mode) noexcept {
    return mode == high_quality_mono || mode == low_quality_mono;
}

/// The numbers that a seed gives, from 0 to 32767. The constants are those of the example in the
/// C standard.
class SeedNumbers {
public:
    explicit constexpr SeedNumbers(std::uint32_t seed) noexcept : state_(seed) {}
    constexpr std::uint32_t next() noexcept {
        state_ = state_ * 1103515245U + 12345U;
        return state_ >> 16U & 0x7FFFU;
    }

private:
    std::uint32_t state_;
};

/// The frames of a delay line. Its size is meant for the base rate and the normal room.
[[nodiscard]] constexpr std::size_t line_frames(std::uint32_t size, std::uint32_t room,
                                                std::uint32_t sample_rate) noexcept {
    const std::uint64_t scale = (std::uint64_t{sample_rate} << 11U) / base_rate; // In 1/2048.
    const std::uint64_t frames = size * scale * std::max(room, 1U) / (2048U * normal_room);
    return static_cast<std::size_t>(std::max<std::uint64_t>(frames, 1));
}

} // namespace

constinit const std::array<ControllerInfo, Reverb::controller_count> Reverb::controller_info{{
    {"dry", "Dry", "", 0, 256, 256, Scaling::level, Scope::module, 1},
    {"wet", "Wet", "", 0, 256, 64, Scaling::level, Scope::module, 2},
    {"feedback", "Feedback", "", 0, 256, 256, Scaling::level, Scope::module, 3},
    {"damp", "Damp", "", 0, 256, 128, Scaling::level, Scope::module, 4},
    {"width", "Width", "", 0, 256, 256, Scaling::level, Scope::module, 5},
    {"freeze", "Freeze", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 6},
    {"mode", "Mode", "HQ/HQmono/LQ/LQmono", 0, 3, 0, Scaling::numeric, Scope::module, 7},
    {"all_pass", "All-pass filter", "off/on/improved", 0, 2, 1, Scaling::numeric, Scope::module, 8},
    {"room_size", "Room size", "", 0, largest_room, normal_room, Scaling::level, Scope::module, 9},
    {"random_seed", "Random seed", "", 0, 32768, 0, Scaling::numeric, Scope::module, 10},
}};

void Reverb::prepare(const PrepareInfo& info) {
    info_ = info;
    // Everything has room for the largest size, so that patterns can change it.
    const auto reserve = [&](DelayLine& line, std::uint32_t size) {
        line = {};
        line.memory.assign(
            line_frames(size / 2 + size + stereo_spread, largest_room, info.sample_rate), 0.0F);
    };
    for (auto& channel : channels_) {
        for (std::size_t i = 0; i < comb_sizes.size(); ++i) {
            reserve(channel.combs[i], comb_sizes[i]);
        }
        for (std::size_t i = 0; i < all_pass_sizes.size(); ++i) {
            reserve(channel.all_passes[i], all_pass_sizes[i]);
        }
        channel.blocker = {};
    }
    used_ = false;
    blocker_pole_ = 1.0F - two_pi * blocker_frequency / static_cast<float>(info.sample_rate);
    static_cast<void>(begin_again());
}

bool Reverb::begin_again() noexcept {
    clear();
    resize();
    update(0);
    return true;
}

void Reverb::resize() noexcept {
    const auto seed = static_cast<std::uint32_t>(values_[random_seed]);
    const auto room = static_cast<std::uint32_t>(values_[room_size]);
    SeedNumbers numbers(seed);
    const auto set = [&](std::size_t c, DelayLine& line, std::uint32_t size) {
        if (seed != 0) {
            size = size / 2 + numbers.next() % size;
        }
        size += c == 0 ? 0 : stereo_spread;
        line.size = std::min(line_frames(size, room, info_.sample_rate), line.memory.size());
        // The position can be beyond the end now. It is still inside of the memory.
        line.touched = std::max(line.touched, line.size);
    };
    for (std::size_t c = 0; c < max_channels; ++c) {
        for (std::size_t i = 0; i < comb_sizes.size(); ++i) {
            set(c, channels_[c].combs[i], comb_sizes[i]);
        }
    }
    for (std::size_t c = 0; c < max_channels; ++c) {
        for (std::size_t i = 0; i < all_pass_sizes.size(); ++i) {
            set(c, channels_[c].all_passes[i], all_pass_sizes[i]);
        }
    }
}

unsigned Reverb::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [this](const Segment& segment) { render(segment); });
    return 2;
}

void Reverb::handle(const Event& event) noexcept {
    if (event.type == EventType::controller) {
        const std::int32_t before = controller(event.controller);
        set_controller(event.controller, event.value);
        if ((event.controller == room_size || event.controller == random_seed) &&
            controller(event.controller) != before) {
            resize(); // Sound on its way stays, as in SunVox.
        }
        update(info_.smoothing_frames);
    } else if (event.type == EventType::stop) {
        clear();
    }
}

void Reverb::clear() noexcept {
    if (!std::exchange(used_, false)) {
        return;
    }
    const auto clear_line = [](DelayLine& line) {
        std::fill_n(line.memory.begin(), line.touched, 0.0F);
        line.touched = line.size;
        line.position = 0;
        line.filtered = 0.0F;
    };
    for (auto& channel : channels_) {
        std::for_each(channel.combs.begin(), channel.combs.end(), clear_line);
        std::for_each(channel.all_passes.begin(), channel.all_passes.end(), clear_line);
        channel.blocker = {};
    }
}

void Reverb::update(std::uint32_t ramp_frames) noexcept {
    if (values_[freeze] != 0) {
        comb_feedback_ = 1.0F;
        comb_input_ = 1.0F;
    } else {
        comb_feedback_ = static_cast<float>(values_[feedback] * 71 / 256 + 179) / 256.0F;
        const float frequency = static_cast<float>(256 - values_[damp]) * 128 + 128;
        const float time = 1.0F / (two_pi * frequency);
        const float frame = 1.0F / static_cast<float>(info_.sample_rate);
        const float alpha = frame / (time + frame);
        comb_input_ = static_cast<float>(static_cast<std::int32_t>(alpha * 256.0F)) / 256.0F;
    }
    dry_gain_.set(values_[dry], ramp_frames);
    // The low quality modes use half of the filters.
    wet_gain_.set(values_[mode] < low_quality ? values_[wet] : values_[wet] * 2, ramp_frames);
    near_gain_.set(values_[width] / 2 + 128, ramp_frames);
}

float Reverb::reverberate(Channel& channel, float input, std::size_t step) const noexcept {
    float sum = 0.0F;
    for (std::size_t i = 0; i < channel.combs.size(); i += step) {
        auto& comb = channel.combs[i];
        float& stored = comb.memory[comb.position];
        const float delayed = stored;
        comb.filtered =
            without_denormals(delayed * comb_input_ + comb.filtered * (1.0F - comb_input_));
        stored = input + comb.filtered * comb_feedback_;
        sum += delayed;
        comb.advance();
    }
    // The other modes are four times as loud as the original one.
    if (values_[all_pass_mode] == no_all_pass) {
        return sum * 4.0F;
    }
    const bool even = values_[all_pass_mode] == even_all_pass;
    for (std::size_t i = 0; i < channel.all_passes.size(); i += step) {
        auto& all_pass = channel.all_passes[i];
        float& stored = all_pass.memory[all_pass.position];
        const float delayed = stored;
        stored = without_denormals(sum + delayed * 0.5F);
        // Subtracting what was stored treats all frequencies alike.
        sum = even ? delayed - stored * 0.5F : delayed - sum;
        all_pass.advance();
    }
    return even ? sum * 4.0F : sum;
}

void Reverb::render(const Segment& segment) noexcept {
    used_ = true;
    const bool mono = is_mono(values_[mode]);
    const std::size_t count = mono ? 1 : max_channels;
    const std::size_t step = values_[mode] < low_quality ? 1 : 2;
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        std::array<float, max_channels> blocked{};
        for (std::size_t c = 0; c < count; ++c) {
            auto& blocker = channels_[c].blocker;
            const float input = segment.inputs[c][i];
            blocker.output =
                without_denormals(input - blocker.input + blocker.output * blocker_pole_);
            blocker.input = input;
            blocked[c] = blocker.output;
        }
        const float input = mono ? blocked[0] : (blocked[0] + blocked[1]) / 2.0F;

        const float dry_gain = dry_gain_.next();
        const float wet_gain = wet_gain_.next();
        const float near_gain = near_gain_.next();
        std::array<float, max_channels> mixed{};
        for (std::size_t c = 0; c < count; ++c) {
            mixed[c] = reverberate(channels_[c], input, step) / 16.0F * wet_gain / 256.0F;
            mixed[c] += segment.inputs[c][i] * dry_gain / 256.0F;
        }
        if (mono) {
            segment.outputs[0][i] = mixed[0];
            segment.outputs[1][i] = mixed[0];
        } else {
            const float far_gain = 256.0F - near_gain;
            const float left = mixed[0] * near_gain / 256.0F + mixed[1] * far_gain / 256.0F;
            // SunVox 2 takes the new left channel here, unlike 1.3b, so the sides aren't alike.
            segment.outputs[1][i] = mixed[1] * near_gain / 256.0F + left * far_gain / 256.0F;
            segment.outputs[0][i] = left;
        }
    }
}

} // namespace tracker::modules
