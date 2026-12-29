// The three band equalizer by Neil C that is published on musicdsp.org, written anew. The
// crossover frequencies were found from the output of SunVox 2.1.4d; see docs/effect-modules.md.

#include "modules/eq.h"

#include <cmath>
#include <numbers>

namespace tracker::modules {

namespace {

constexpr double low_crossover = 1000.0;
constexpr double high_crossover = 5000.0;

float filter_step(double frequency, std::uint32_t sample_rate) noexcept {
    // At low rates the step stops at 1. Towards 2 the filters would start to ring, then run away.
    const double limited = std::min(frequency, sample_rate / 6.0);
    return static_cast<float>(2.0 * std::sin(std::numbers::pi * limited / sample_rate));
}

/// Four one-pole low-pass filters in a row.
float low_pass(std::array<float, 4>& poles, float input, float step) noexcept {
    for (float& pole : poles) {
        pole = without_denormals(pole + step * (input - pole));
        input = pole;
    }
    return input;
}

} // namespace

constinit const std::array<ControllerInfo, Eq::controller_count> Eq::controller_info{{
    {"low", "Low", "", 0, 512, 256, Scaling::level, Scope::module, 1},
    {"middle", "Middle", "", 0, 512, 256, Scaling::level, Scope::module, 2},
    {"high", "High", "", 0, 512, 256, Scaling::level, Scope::module, 3},
    {"mono", "Channels", "stereo/mono", 0, 1, 0, Scaling::numeric, Scope::module, 4},
}};

void Eq::prepare(const PrepareInfo& info) {
    info_ = info;
    low_step_ = filter_step(low_crossover, info.sample_rate);
    high_step_ = filter_step(high_crossover, info.sample_rate);
    static_cast<void>(begin_again());
}

bool Eq::begin_again() noexcept {
    states_ = {};
    for (std::size_t i = 0; i < gains_.size(); ++i) {
        gains_[i].set(values_[i], 0);
    }
    return true;
}

unsigned Eq::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args,
        [this](const Event& event) {
            if (event.type == EventType::controller) {
                set_controller(event.controller, event.value);
                for (std::size_t i = 0; i < gains_.size(); ++i) {
                    gains_[i].set(values_[i], info_.smoothing_frames);
                }
            } else if (event.type == EventType::stop) {
                states_ = {};
            }
        },
        [this](const Segment& segment) { render(segment); });
    return 2;
}

void Eq::render(const Segment& segment) noexcept {
    const std::size_t channels = values_[mono] != 0 ? 1 : max_channels;
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        const float low_gain = gains_[low].next() / 256.0F;
        const float middle_gain = gains_[middle].next() / 256.0F;
        const float high_gain = gains_[high].next() / 256.0F;
        for (std::size_t c = 0; c < channels; ++c) {
            State& state = states_[c];
            const float input = segment.inputs[c][i];
            const float low_band = low_pass(state.lows, input, low_step_);
            const float upper = low_pass(state.uppers, input, high_step_);
            // The bands add up to the input of three frames ago.
            const float delayed = state.history[2];
            state.history = {input, state.history[0], state.history[1]};
            segment.outputs[c][i] = low_band * low_gain + (upper - low_band) * middle_gain +
                                    (delayed - upper) * high_gain;
        }
    }
    if (channels == 1) {
        std::copy_n(segment.outputs[0], segment.frames, segment.outputs[1]);
    }
}

} // namespace tracker::modules
