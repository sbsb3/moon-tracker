// Written from the user manual and the output of SunVox 2.1.4d; see docs/effect-modules.md.

#include "modules/amplifier.h"

#include <cmath>

namespace tracker::modules {

constinit const std::array<ControllerInfo, Amplifier::controller_count> Amplifier::controller_info{{
    {"volume", "Volume", "", 0, 1024, 256, Scaling::level, Scope::module, 1},
    {"balance", "Balance", "", 0, 256, 128, Scaling::level, Scope::module, 2, false, 128},
    {"dc_offset", "DC offset", "", 0, 256, 128, Scaling::level, Scope::module, 3, false, 128},
    {"inverse", "Inverse", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 4},
    {"width", "Stereo width", "", 0, 256, 128, Scaling::level, Scope::module, 5},
    {"absolute", "Absolute", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 6},
    {"fine_volume", "Fine volume", "", 0, 32768, 32768, Scaling::level, Scope::module, 7},
    {"gain", "Gain", "", 0, 5000, 1, Scaling::level, Scope::module, 8},
    {"bipolar_offset", "Bipolar DC offset", "", 0, 32768, 16384, Scaling::level, Scope::module, 9,
     false, 16384},
}};

void Amplifier::prepare(const PrepareInfo& info) {
    info_ = info;
    static_cast<void>(begin_again());
}

bool Amplifier::begin_again() noexcept {
    update(0);
    return true;
}

void Amplifier::update(std::uint32_t ramp_frames) noexcept {
    for (std::size_t i = 0; i < smooth_.size(); ++i) {
        smooth_[i].set(values_[i], ramp_frames);
    }
}

unsigned Amplifier::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args,
        [this](const Event& event) {
            if (event.type == EventType::controller) {
                set_controller(event.controller, event.value);
                update(info_.smoothing_frames);
            }
        },
        [this](const Segment& segment) { render(segment); });
    // An offset makes sound out of silence, so it can't tell when to stop.
    return 2;
}

void Amplifier::render(const Segment& segment) noexcept {
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        const float level = smooth_[volume].next();
        const float scale = smooth_[fine_volume].next() / 32768.0F * smooth_[gain].next() / 256.0F;
        const float pan = smooth_[balance].next() / 128.0F;
        const std::array<float, max_channels> sides{pan > 1.0F ? 2.0F - pan : 1.0F,
                                                    pan < 1.0F ? pan : 1.0F};
        const float offset = (smooth_[dc_offset].next() - 128.0F) / 128.0F;
        const float bipolar = (smooth_[bipolar_offset].next() - 16384.0F) / 16384.0F;
        const float spread = smooth_[width].next() / 128.0F;

        std::array<float, max_channels> frame{};
        for (std::size_t c = 0; c < max_channels; ++c) {
            // SunVox keeps volume and balance together in whole 1/256 steps.
            float value = segment.inputs[c][i] * (std::floor(level * sides[c]) * scale) + offset;
            if (bipolar > 0.0F) {
                value += value < 0.0F ? -bipolar : bipolar;
            } else if (bipolar < 0.0F) {
                // Towards zero, and no further.
                value = std::copysign(std::max(std::fabs(value) + bipolar, 0.0F), value);
            }
            if (values_[absolute] != 0) {
                value = std::fabs(value);
            }
            frame[c] = values_[inverse] != 0 ? -value : value;
        }
        if (spread != 1.0F) {
            const float middle = (frame[0] + frame[1]) * 0.5F;
            const float side = (frame[0] - frame[1]) * 0.5F * spread;
            frame = {middle + side, middle - side};
        }
        for (std::size_t c = 0; c < max_channels; ++c) {
            segment.outputs[c][i] = frame[c];
        }
    }
}

} // namespace tracker::modules
