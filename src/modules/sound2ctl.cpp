// Written from the description in the SunVox manual, and from what SunVox 2.1.4d does when it is
// used as a black box. docs/event-modules.md has the details and the guesses.

#include "modules/sound2ctl.h"

#include "modules/event_tools.h"

#include <cmath>

namespace tracker::modules {

namespace {

enum Mode : std::uint8_t { single_frame, average };

} // namespace

constinit const std::array<ControllerInfo, Sound2Ctl::controller_count> Sound2Ctl::controller_info{{
    {"sample_rate", "Sample rate", "Hz", 1, 32768, 50, Scaling::level, Scope::module, 1},
    {"channels", "Channels", "mono/stereo", 0, 1, 0, Scaling::numeric, Scope::module, 2},
    {"absolute", "Absolute", "off/on", 0, 1, 1, Scaling::numeric, Scope::module, 3},
    {"gain", "Gain", "", 0, 1024, 256, Scaling::level, Scope::module, 4},
    {"smooth", "Smooth", "", 0, 256, 128, Scaling::level, Scope::module, 5},
    {"mode", "Mode", "LQ/HQ", 0, 1, 1, Scaling::numeric, Scope::module, 6},
    {"out_min", "OUT min", "", 0, 32768, 0, Scaling::level, Scope::module, 7},
    {"out_max", "OUT max", "", 0, 32768, 32768, Scaling::level, Scope::module, 8},
    {"out_controller", "OUT controller", "", 0, 255, 0, Scaling::numeric, Scope::module, 9},
    {"record",
     "Record values",
     "off/on",
     0,
     1,
     0,
     Scaling::numeric,
     Scope::module,
     0x7F,
     false,
     0,
     {0, 0, 0, 1}},
    {"only_changes",
     "Send only changes",
     "off/on",
     0,
     1,
     1,
     Scaling::numeric,
     Scope::module,
     0x7E,
     false,
     0,
     {0, 1, 0, 1}},
}};

void Sound2Ctl::prepare(const PrepareInfo& info) {
    sample_rate_ = info.sample_rate;
    reset();
}

void Sound2Ctl::reset() noexcept {
    clock_.reset(sample_rate_);
    clock_.set_rate(values_[rate]);
    sum_ = 0.0F;
    frames_ = 0;
    level_ = 0.0F;
    last_sent_ = -1;
}

unsigned Sound2Ctl::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args,
        [this](const Event& event) {
            if (event.type == EventType::controller) {
                set_controller(event.controller, event.value);
                clock_.set_rate(values_[rate]);
            } else if (event.type == EventType::stop) {
                reset();
            }
        },
        [&](const Segment& segment) {
            for (std::uint32_t done = 0; done < segment.frames;) {
                const auto frames = std::min(clock_.frames_left(), segment.frames - done);
                listen(segment, done, frames);
                done += frames;
                if (clock_.advance(frames) && args.event_output != nullptr) {
                    send(*args.event_output, segment.offset + done);
                }
            }
        });
    return 0;
}

void Sound2Ctl::listen(const Segment& segment, std::uint32_t first, std::uint32_t frames) noexcept {
    if (values_[mode] == single_frame && frames > 0) {
        // Only the last frame before the step counts.
        first += frames - 1;
        frames = 1;
        sum_ = 0.0F;
        frames_ = 0;
    }
    for (std::uint32_t i = first; i < first + frames; ++i) {
        float value = segment.inputs[0][i];
        if (values_[channels] != 0) {
            value = (value + segment.inputs[1][i]) / 2.0F;
        }
        sum_ += values_[absolute] != 0 ? std::fabs(value) : value;
    }
    frames_ += frames;
}

void Sound2Ctl::send(EventOutput& output, std::uint32_t offset) noexcept {
    float value = sum_ / static_cast<float>(std::max(frames_, 1U)) *
                  static_cast<float>(values_[gain]) / 256.0F;
    sum_ = 0.0F;
    frames_ = 0;
    if (values_[absolute] == 0) {
        value = (value + 1.0F) / 2.0F; // Silence is in the middle.
    }
    value = std::clamp(value, 0.0F, 1.0F);
    // Not quite all of the last level, or the highest setting would never let go.
    const float kept = std::min(static_cast<float>(values_[smooth]) / 256.0F, 256.0F / 257.0F);
    level_ += (value - level_) * (1.0F - kept);
    const auto level = static_cast<std::int32_t>(
        std::lround(std::clamp(level_, 0.0F, 1.0F) * static_cast<float>(automation_max)));
    const auto result = between(values_[out_min], values_[out_max], level);
    if (result == last_sent_ && values_[only_changes] != 0) {
        return;
    }
    last_sent_ = result;
    output.automate(EventOutput::all_ports, static_cast<std::uint8_t>(values_[out_controller]),
                    result, offset);
}

} // namespace tracker::modules
