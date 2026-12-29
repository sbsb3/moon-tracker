// Written from the user manual and the output of SunVox 2.1.4d; see docs/effect-modules.md.

#include "modules/waveshaper.h"

#include <cmath>
#include <cstdlib>
#include <numbers>

namespace tracker::modules {

constinit const std::array<ControllerInfo, WaveShaper::controller_count>
    WaveShaper::controller_info{{
        {"input_volume", "Input volume", "", 0, 512, 256, Scaling::level, Scope::module, 1},
        {"mix", "Mix", "", 0, 256, 256, Scaling::level, Scope::module, 2},
        {"output_volume", "Output volume", "", 0, 512, 256, Scaling::level, Scope::module, 3},
        {"symmetric", "Symmetric", "off/on", 0, 1, 1, Scaling::numeric, Scope::module, 4},
        {"mode", "Mode", "HQ/HQ mono/LQ/LQ mono", 0, 3, 0, Scaling::numeric, Scope::module, 5},
        {"dc_filter", "DC filter", "off/on", 0, 1, 1, Scaling::numeric, Scope::module, 6},
    }};

WaveShaper::WaveShaper() noexcept {
    // A straight line, which changes nothing but the loudest parts.
    for (std::size_t i = 0; i < points; ++i) {
        curve_[i] = static_cast<std::uint16_t>(i * 256);
    }
}

void WaveShaper::load_data(std::span<const DataBlock> blocks, std::vector<std::string>& issues) {
    const auto bytes = find_data(blocks, 0);
    if (bytes.empty()) {
        return;
    }
    if (bytes.size() < points * 2) {
        issues.emplace_back("the curve is too short");
        return;
    }
    for (std::size_t i = 0; i < points; ++i) {
        curve_[i] = static_cast<std::uint16_t>(read_u16(bytes, i * 2));
    }
}

void WaveShaper::prepare(const PrepareInfo& info) {
    info_ = info;
    // The filter of the DC Blocker.
    pole_ = static_cast<float>(1.0 - 10.0 * std::numbers::pi / info.sample_rate);
    static_cast<void>(begin_again());
}

bool WaveShaper::begin_again() noexcept {
    dc_ = {};
    update(0);
    return true;
}

void WaveShaper::update(std::uint32_t ramp_frames) noexcept {
    input_volume_.set(values_[input_volume], ramp_frames);
    mix_.set(values_[mix], ramp_frames);
    output_volume_.set(values_[output_volume], ramp_frames);
}

unsigned WaveShaper::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args,
        [this](const Event& event) {
            if (event.type == EventType::controller) {
                set_controller(event.controller, event.value);
                update(info_.smoothing_frames);
            } else if (event.type == EventType::stop) {
                dc_ = {};
            }
        },
        [this](const Segment& segment) { render(segment); });
    // A curve can make sound out of silence, so it can't tell when to stop.
    return 2;
}

float WaveShaper::shape(float input) const noexcept {
    const bool mirrored = values_[symmetric] != 0;
    // The first half of the modes interpolates between points; the other takes one of them.
    if (values_[mode] >= 2) {
        // As if the input were a 16 bit number.
        const float scaled = input * 32768.0F;
        const auto sample = static_cast<std::int32_t>(
            scaled > -32768.0F ? std::min(scaled, 32767.0F) : -32768.0F); // Also for a NaN.
        if (!mirrored) {
            const auto index = static_cast<std::size_t>(sample + 32768) / 256;
            return static_cast<float>(curve_[index]) / 32768.0F - 1.0F;
        }
        const auto index = std::min(static_cast<std::size_t>(std::abs(sample)) / 128, points - 1);
        const float level = static_cast<float>(curve_[index] / 2) / 32768.0F;
        // Zero counts as negative here.
        return sample > 0 ? level : -level;
    }
    float position = mirrored ? std::fabs(input) * 256.0F : (input + 1.0F) * 128.0F;
    // SunVox stops one step of a 16 bit input short of the last point.
    const float last = 255.0F - (mirrored ? 1.0F / 128.0F : 1.0F / 256.0F);
    position = position > 0.0F ? std::min(position, last) : 0.0F; // Also for a NaN.

    const auto index = static_cast<std::size_t>(position);
    const auto below = static_cast<float>(curve_[index]);
    const auto above = static_cast<float>(curve_[index + 1]);
    const float point = below + (above - below) * (position - static_cast<float>(index));
    if (!mirrored) {
        return point / 32768.0F - 1.0F;
    }
    // Both halves of the wave get the whole curve, at half its height.
    const float level = point / 65536.0F;
    return input < 0.0F ? -level : level;
}

void WaveShaper::render(const Segment& segment) noexcept {
    const std::size_t channels = values_[mode] % 2 != 0 ? 1 : max_channels;
    const bool filtered = values_[dc_filter] != 0;
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        const float gain = input_volume_.next() / 256.0F;
        const float wet = mix_.next() / 256.0F;
        const float volume = output_volume_.next() / 256.0F;
        for (std::size_t c = 0; c < channels; ++c) {
            const float input = segment.inputs[c][i];
            float value = (input + (shape(input * gain) - input) * wet) * volume;
            if (filtered) {
                DcState& state = dc_[c];
                state.output = without_denormals(value - state.input + pole_ * state.output);
                state.input = value;
                value = state.output;
            }
            segment.outputs[c][i] = value;
        }
    }
    if (channels == 1) {
        std::copy_n(segment.outputs[0], segment.frames, segment.outputs[1]);
    }
}

} // namespace tracker::modules
