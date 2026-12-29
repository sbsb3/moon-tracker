// Written from the output of SunVox 2.1.4d; see docs/effect-modules.md.

#include "modules/dc_blocker.h"

#include "modules/dsp.h"

#include <numbers>

namespace tracker::modules {

constinit const std::array<ControllerInfo, DcBlocker::controller_count> DcBlocker::controller_info{{
    {"mono", "Channels", "stereo/mono", 0, 1, 0, Scaling::numeric, Scope::module, 1},
}};

void DcBlocker::prepare(const PrepareInfo& info) {
    // A high-pass filter at 5 Hz.
    pole_ = static_cast<float>(1.0 - 10.0 * std::numbers::pi / info.sample_rate);
    static_cast<void>(begin_again());
}

bool DcBlocker::begin_again() noexcept {
    states_ = {};
    return true;
}

unsigned DcBlocker::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args,
        [this](const Event& event) {
            if (event.type == EventType::controller) {
                set_controller(event.controller, event.value);
            } else if (event.type == EventType::stop) {
                states_ = {};
            }
        },
        [this](const Segment& segment) {
            const std::size_t channels = values_[mono] != 0 ? 1 : max_channels;
            for (std::size_t c = 0; c < channels; ++c) {
                State& state = states_[c];
                for (std::uint32_t i = 0; i < segment.frames; ++i) {
                    const float input = segment.inputs[c][i];
                    state.output = without_denormals(input - state.input + pole_ * state.output);
                    state.input = input;
                    segment.outputs[c][i] = state.output;
                }
            }
            if (channels == 1) {
                std::copy_n(segment.outputs[0], segment.frames, segment.outputs[1]);
            }
        });
    return 2;
}

} // namespace tracker::modules
