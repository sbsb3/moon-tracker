// Written from the output of SunVox 2.1.4d; see docs/effect-modules.md.

#include "modules/smooth.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace tracker::modules {

constinit const std::array<ControllerInfo, Smooth::controller_count> Smooth::controller_info{{
    {"rise", "Rise", "", 0, 32768, 5000, Scaling::level, Scope::module, 1},
    {"fall", "Fall", "", 0, 32768, 5000, Scaling::level, Scope::module, 2},
    {"fall_is_rise", "Fall = Rise", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 3},
    {"scale", "Scale", "%", 0, 400, 100, Scaling::level, Scope::module, 4},
    {"mode", "Mode", "linear/low-pass filter", 0, 1, 0, Scaling::numeric, Scope::module, 5},
    {"mono", "Channels", "stereo/mono", 0, 1, 0, Scaling::numeric, Scope::module, 6},
}};

void Smooth::prepare(const PrepareInfo& info) {
    sample_rate_ = info.sample_rate;
    static_cast<void>(begin_again());
}

bool Smooth::begin_again() noexcept {
    levels_ = {};
    update();
    return true;
}

void Smooth::update() noexcept {
    const auto speed = [this](std::int32_t value) {
        const double step = value * (values_[scale] / 100.0) / sample_rate_;
        return values_[mode] == linear ? step : 1.0 - std::exp(-2.0 * std::numbers::pi * step);
    };
    up_ = speed(values_[rise]);
    down_ = values_[fall_is_rise] != 0 ? up_ : speed(values_[fall]);
}

unsigned Smooth::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args,
        [this](const Event& event) {
            if (event.type == EventType::controller) {
                set_controller(event.controller, event.value);
                update();
            } else if (event.type == EventType::stop) {
                levels_ = {};
            }
        },
        [this](const Segment& segment) {
            const std::size_t channels = values_[mono] != 0 ? 1 : max_channels;
            const bool filter = values_[mode] == low_pass;
            for (std::size_t c = 0; c < channels; ++c) {
                double level = levels_[c];
                for (std::uint32_t i = 0; i < segment.frames; ++i) {
                    const double distance = segment.inputs[c][i] - level;
                    if (filter) {
                        level += distance * (distance > 0.0 ? up_ : down_);
                        if (std::fabs(level) < 1.0e-15) { // Avoids denormal numbers.
                            level = 0.0;
                        }
                    } else {
                        level += std::clamp(distance, -down_, up_);
                    }
                    segment.outputs[c][i] = static_cast<float>(level);
                }
                levels_[c] = level;
            }
            if (channels == 1) {
                std::copy_n(segment.outputs[0], segment.frames, segment.outputs[1]);
            }
        });
    return 2;
}

} // namespace tracker::modules
