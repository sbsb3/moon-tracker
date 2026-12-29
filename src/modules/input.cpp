// Written from the output of SunVox 2.1.4d; see docs/input.md.

#include "modules/input.h"

#include <cmath>

namespace tracker::modules {

namespace {

constexpr std::int32_t unity_volume = 256;

} // namespace

constinit const std::array<ControllerInfo, Input::controller_count> Input::controller_info{{
    {"volume", "Volume", "", 0, 1024, unity_volume, Scaling::level, Scope::module, 1},
    {"stereo", "Channels", "mono/stereo", 0, 1, 0, Scaling::numeric, Scope::module, 2},
}};

void Input::prepare(const PrepareInfo& info) {
    info_ = info;
    volume_.set(values_[volume], 0);
}

std::vector<std::string> Input::issues() const {
    if (info_.songs > 1) {
        return {"no sound from outside gets into a MetaModule"};
    }
    return {};
}

unsigned Input::process(const ProcessArgs& args) noexcept {
    const bool silent = args.outside[0] == nullptr || args.outside[1] == nullptr;
    for_each_segment(
        args,
        [this](const Event& event) {
            if (event.type == EventType::controller) {
                set_controller(event.controller, event.value);
                volume_.set(values_[volume], info_.smoothing_frames);
            }
        },
        [&](const Segment& segment) {
            const std::size_t right = values_[stereo] != 0 ? 1 : 0;
            for (std::uint32_t i = 0; i < segment.frames; ++i) {
                const float level = volume_.next() / static_cast<float>(unity_volume);
                for (std::size_t c = 0; c < max_channels; ++c) {
                    const float sample =
                        silent ? 0.0F : args.outside[c == 0 ? 0 : right][segment.offset + i];
                    // Whatever a driver delivers, filters must not keep it for ever.
                    segment.outputs[c][i] = std::isfinite(sample) ? sample * level : 0.0F;
                }
            }
        });
    return silent ? 0 : 2;
}

} // namespace tracker::modules
