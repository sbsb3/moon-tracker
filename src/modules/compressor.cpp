// Written from the user manual and the output of SunVox 2.1.4d; see docs/effect-modules.md.

#include "modules/compressor.h"

#include <cmath>

namespace tracker::modules {

constinit const std::array<ControllerInfo, Compressor::controller_count>
    Compressor::controller_info{{
        {"volume", "Volume", "", 0, 512, 256, Scaling::level, Scope::module, 1},
        {"threshold", "Threshold", "", 0, 512, 256, Scaling::level, Scope::module, 2},
        {"slope", "Slope", "%", 0, 200, 100, Scaling::level, Scope::module, 3},
        {"attack", "Attack", "ms", 0, 500, 1, Scaling::level, Scope::module, 4},
        {"release", "Release", "ms", 1, 1000, 300, Scaling::level, Scope::module, 5},
        {"mode", "Mode", "peak/RMS/peak without delay", 0, 2, 0, Scaling::numeric, Scope::module,
         6},
        {"side_chain", "Side chain input", "", 0, 32, 0, Scaling::numeric, Scope::module, 7},
    }};

void Compressor::prepare(const PrepareInfo& info) {
    info_ = info;
    // The window and the delay last 1 ms.
    delay_.resize(info.sample_rate / 1000);
    static_cast<void>(begin_again());
}

bool Compressor::begin_again() noexcept {
    volume_.set(values_[volume], 0);
    update_times();
    restart();
    return true;
}

void Compressor::restart() noexcept {
    delay_.clear();
    position_ = 0;
    peak_ = 0.0F;
    squares_ = 0.0F;
    from_ = to_ = gain_ = 1.0F;
}

void Compressor::update_times() noexcept {
    const auto keep = [this](std::int32_t milliseconds) {
        const double frames = info_.sample_rate * (milliseconds / 1000.0);
        return milliseconds == 0 ? 0.0F : static_cast<float>(std::exp(-1.0 / frames));
    };
    attack_keep_ = keep(values_[attack]);
    release_keep_ = keep(values_[release]);
}

float Compressor::gain_for(float level) const noexcept {
    const float limit = static_cast<float>(values_[threshold]) / 256.0F;
    const float strength = static_cast<float>(values_[slope]) / 100.0F;
    if (!(level > limit) || strength == 0.0F) {
        return 1.0F;
    }
    return limit / (limit + strength * (level - limit));
}

void Compressor::follow(float target) noexcept {
    const float keep = target < gain_ ? attack_keep_ : release_keep_;
    gain_ = target + without_denormals((gain_ - target) * keep);
}

void Compressor::handle(const Event& event) noexcept {
    if (event.type == EventType::controller) {
        set_controller(event.controller, event.value);
        volume_.set(values_[volume], info_.smoothing_frames);
        update_times();
    } else if (event.type == EventType::stop) {
        restart();
    }
}

unsigned Compressor::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) {
            // The number counts the links, from 1.
            const auto number = static_cast<std::size_t>(values_[side_chain]);
            const InputLink* side = nullptr;
            if (number > 0 && number <= args.links.size() && args.links[number - 1][0] != nullptr) {
                side = &args.links[number - 1];
            }
            render(segment, side);
        });
    return 2;
}

void Compressor::render(const Segment& segment, const InputLink* side) noexcept {
    const auto buffer = delay_.open();
    const std::uint32_t window = delay_.size();
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        // The side chain only controls; it isn't heard.
        std::array<float, max_channels> sound{};
        std::array<float, max_channels> control{};
        for (std::size_t c = 0; c < max_channels; ++c) {
            sound[c] = segment.inputs[c][i];
            control[c] = sound[c];
            if (side != nullptr) {
                control[c] = (*side)[c][segment.offset + i];
                sound[c] -= control[c];
            }
        }
        const float level = static_cast<float>(volume_.next()) / 256.0F;

        std::array<float, max_channels> delayed{};
        for (std::size_t c = 0; c < max_channels; ++c) {
            delayed[c] = buffer[c][position_];
            buffer[c][position_] = sound[c];
        }
        if (values_[mode] == peak_without_delay) {
            follow(gain_for(std::max(std::fabs(control[0]), std::fabs(control[1]))));
            delayed = sound;
        } else {
            follow(from_ +
                   (to_ - from_) * static_cast<float>(position_) / static_cast<float>(window));
            for (std::size_t c = 0; c < max_channels; ++c) {
                peak_ = std::max(peak_, std::fabs(control[c]));
                squares_ += control[c] * control[c];
            }
        }
        for (std::size_t c = 0; c < max_channels; ++c) {
            segment.outputs[c][i] = delayed[c] * gain_ * level;
        }

        if (++position_ == window) {
            position_ = 0;
            const float loudest =
                values_[mode] == rms
                    ? std::sqrt(squares_ / static_cast<float>(window * max_channels))
                    : peak_;
            from_ = to_;
            to_ = values_[mode] == peak_without_delay ? 1.0F : gain_for(loudest);
            peak_ = 0.0F;
            squares_ = 0.0F;
        }
    }
}

} // namespace tracker::modules
