// Written from the description in the SunVox manual, and from what SunVox 2.1.4d does when it is
// used as a black box. The layout of the data is the one that Radiant Voices documents.
// docs/event-modules.md has the details and the guesses.

#include "modules/multictl.h"

#include "modules/event_tools.h"

#include <cmath>

namespace tracker::modules {

namespace {

constexpr std::int32_t no_offset = 16384;
constexpr std::int32_t immediate = 1000;
constexpr std::int32_t curve_step = 128;

constexpr std::uint32_t targets_block = 0;
constexpr std::uint32_t curve_block = 1;
constexpr std::size_t target_size = 32;  ///< Eight numbers, of which four are used.
constexpr std::uint32_t same_module = 1; ///< Flag: the module of the target before.

} // namespace

constinit const std::array<ControllerInfo, MultiCtl::controller_count> MultiCtl::controller_info{{
    {"value", "Value", "", 0, 32768, 0, Scaling::level, Scope::module, 1},
    {"gain", "Gain", "", 0, 1024, 256, Scaling::level, Scope::module, 2},
    {"quantization", "Quantization", "levels", 0, 32768, 32768, Scaling::level, Scope::module, 3},
    {"out_offset", "OUT offset", "", 0, 32768, no_offset, Scaling::level, Scope::module, 4, false,
     no_offset},
    {"response", "Response", "", 0, 1000, immediate, Scaling::level, Scope::module, 5},
    {"sample_rate", "Sample rate", "Hz", 1, 32768, 150, Scaling::level, Scope::module, 6},
}};

MultiCtl::MultiCtl() {
    for (std::size_t i = 0; i < curve_.size(); ++i) {
        curve_[i] = static_cast<std::int32_t>(i) * curve_step;
    }
    // Links to controllers need no data.
    for (std::size_t i = 0; i < targets_.size(); ++i) {
        targets_[i].port = static_cast<std::uint32_t>(i);
    }
}

void MultiCtl::load_data(std::span<const DataBlock> blocks, std::vector<std::string>& issues) {
    const auto targets = find_data(blocks, targets_block);
    std::uint32_t port = 0;
    const auto stored = std::min(targets_.size(), targets.size() / target_size);
    for (std::size_t i = 0; i < stored; ++i) {
        const auto bytes = targets.subspan(i * target_size, target_size);
        if (i > 0 && (read_u32(bytes, 12) & same_module) == 0) {
            ++port;
        }
        const auto level = [&](std::size_t offset) {
            return static_cast<std::int32_t>(
                std::min(read_u32(bytes, offset), static_cast<std::uint32_t>(automation_max)));
        };
        const auto controller = read_u32(bytes, 8);
        targets_[i] = {port, level(0), level(4),
                       static_cast<std::uint8_t>(controller <= 255 ? controller : 0), -1};
    }
    for (auto i = stored; i > 0 && i < targets_.size(); ++i) {
        targets_[i].port = ++port;
    }
    if (const auto curve = find_data(blocks, curve_block); curve.size() >= curve_points * 2) {
        for (std::size_t i = 0; i < curve_.size(); ++i) {
            curve_[i] = std::min(read_u16(curve, i * 2), automation_max);
        }
    } else if (!curve.empty()) {
        issues.emplace_back("the curve is damaged");
    }
}

void MultiCtl::prepare(const PrepareInfo& info) {
    sample_rate_ = info.sample_rate;
    reset();
}

void MultiCtl::reset() noexcept {
    clock_.reset(sample_rate_);
    clock_.set_rate(values_[rate]);
    current_ = values_[value];
    send_all_ = false;
}

unsigned MultiCtl::process(const ProcessArgs& args) noexcept {
    if (args.event_output == nullptr) {
        return 0;
    }
    for_each_segment(
        args,
        [&](const Event& event) {
            if (event.type == EventType::controller) {
                change(event, *args.event_output);
            } else if (event.type == EventType::stop) {
                reset();
            }
        },
        [&](const Segment& segment) {
            for (std::uint32_t done = 0; done < segment.frames;) {
                const auto frames = std::min(clock_.frames_left(), segment.frames - done);
                done += frames;
                if (clock_.advance(frames)) {
                    step(segment.offset + done, *args.event_output);
                }
            }
        });
    return 0;
}

void MultiCtl::change(const Event& event, EventOutput& output) noexcept {
    set_controller(event.controller, event.value);
    clock_.set_rate(values_[rate]);
    if (event.controller == value) {
        // The same value counts too: something else may have moved the targets.
        if (values_[response] == immediate) {
            current_ = values_[value];
            send(true, event.offset, output);
        } else {
            send_all_ = true;
        }
    } else if (event.controller != rate && event.controller != response) {
        send(false, event.offset, output);
    }
}

void MultiCtl::step(std::uint32_t offset, EventOutput& output) noexcept {
    const double distance = values_[value] - current_;
    if (distance == 0.0 && !send_all_) {
        return;
    }
    if (std::fabs(distance) < 1.0) {
        current_ = values_[value];
    } else {
        const double share = static_cast<double>(std::max(values_[response], 1)) / immediate;
        current_ += distance * share * share;
    }
    send(std::exchange(send_all_, false), offset, output);
}

void MultiCtl::send(bool all, std::uint32_t offset, EventOutput& output) noexcept {
    const auto level = output_level();
    for (std::size_t i = 0; i < targets_.size(); ++i) {
        auto& target = targets_[i];
        // A link to a controller needs no number, but only the first target of its port counts.
        if (output.has_controller(target.port) ? i > 0 && targets_[i - 1].port == target.port
                                               : target.controller == 0) {
            continue;
        }
        const auto result = between(target.min, target.max, level);
        if (all || result != target.last_sent) {
            target.last_sent = result;
            output.automate(target.port, target.controller, result, offset);
        }
    }
}

std::int32_t MultiCtl::output_level() const noexcept {
    const auto input =
        std::min(static_cast<std::int32_t>(current_) * values_[gain] / 256, automation_max);
    const auto point = static_cast<std::size_t>(input / curve_step);
    std::int32_t level = curve_[point];
    if (point + 1 < curve_.size()) {
        level += (curve_[point + 1] - level) * (input % curve_step) / curve_step;
    }
    if (values_[quantization] < automation_max) {
        // The highest level is reached only at the very end of the range.
        const std::int64_t steps = std::max(values_[quantization] - 1, 1);
        level = static_cast<std::int32_t>(level * steps / automation_max * automation_max / steps);
    }
    return std::clamp(level + values_[out_offset] - no_offset, 0, automation_max);
}

} // namespace tracker::modules
