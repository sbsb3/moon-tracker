// Written from the output of SunVox 2.1.4d; see docs/feedback.md.

#include "modules/feedback.h"

namespace tracker::modules {

namespace {

constexpr std::int32_t full_volume = 10000;

} // namespace

constinit const std::array<ControllerInfo, Feedback::controller_count> Feedback::controller_info{{
    {"volume", "Volume", "", 0, full_volume, 1000, Scaling::level, Scope::module, 1},
    {"mono", "Channels", "stereo/mono", 0, 1, 0, Scaling::numeric, Scope::module, 2},
}};

void Feedback::prepare(const PrepareInfo& info) {
    info_ = info;
    volume_.set(values_[volume], 0);
}

unsigned Feedback::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args,
        [this](const Event& event) {
            if (event.type == EventType::controller) {
                set_controller(event.controller, event.value);
                volume_.set(values_[volume], info_.smoothing_frames);
            }
        },
        [this](const Segment& segment) {
            const std::size_t right = values_[mono] != 0 ? 0 : 1;
            for (std::uint32_t i = 0; i < segment.frames; ++i) {
                const float level = volume_.next() / static_cast<float>(full_volume);
                segment.outputs[0][i] = segment.inputs[0][i] * level;
                segment.outputs[1][i] = segment.inputs[right][i] * level;
            }
        });
    return 2;
}

} // namespace tracker::modules
