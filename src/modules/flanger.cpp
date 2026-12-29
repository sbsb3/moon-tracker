// Ported from the SunVox 1.3b engine, psynth/psynths_flanger.cpp.
// Copyright (C) 2002 - 2008 Alex Zolotov <nightradio@gmail.com>
// BSD-3-Clause; see THIRD_PARTY_NOTICES.md for the notice and PROVENANCE.md for the changes.
//
// The units of the vibrato, notes and the way the delay is read between two frames are later than
// that. They were written from the output of SunVox 2.1.4d; see docs/effect-modules.md.

#include "modules/flanger.h"

#include "modules/filter_lfo.h"
#include "modules/sine_table.h"

#include <algorithm>

namespace tracker::modules {

namespace {

constexpr std::uint32_t buffers_per_second = 64;
constexpr std::int32_t shortest_delay = 8;
constexpr std::int32_t longest_delay = 1000;
constexpr std::uint32_t frame_parts = 1000;     ///< Steps of the vibrato's clock in a frame.
constexpr unsigned delay_bits = 19;             ///< Fractional bits of the moving delay.
constexpr unsigned step_bits = 5;               ///< Those used to blend two samples.
constexpr unsigned frame_bits = 10 + step_bits; ///< The buffer has 1024 units of the delay.

} // namespace

constinit const std::array<ControllerInfo, Flanger::controller_count> Flanger::controller_info{{
    {"dry", "Dry", "", 0, 256, 256, Scaling::level, Scope::module, 1},
    {"wet", "Wet", "", 0, 256, 128, Scaling::level, Scope::module, 2},
    {"feedback", "Feedback", "", 0, 256, 128, Scaling::level, Scope::module, 3},
    {"delay", "Delay", "", 8, 1000, 200, Scaling::level, Scope::module, 4},
    {"response", "Response", "", 0, 256, 10, Scaling::level, Scope::module, 5},
    {"vibrato_speed", "Vibrato speed", "", 0, 512, 8, Scaling::level, Scope::module, 6},
    {"vibrato_power", "Vibrato power", "", 0, 256, 32, Scaling::level, Scope::module, 7},
    {"vibrato_type", "Vibrato type", "half sine/sine", 0, 1, 0, Scaling::numeric, Scope::module, 8},
    {"set_vibrato_phase", "Set vibrato phase", "", 0, 256, 0, Scaling::level, Scope::module, 9},
    // Its own unit is 200 / 4096 Hz.
    {"vibrato_unit", "Vibrato speed unit", "Hz/20, ms, Hz, tick, line, line/2, line/3", 0, 6, 0,
     Scaling::numeric, Scope::module, 10},
    // Not a setting of SunVox: it looks at the version of the song. The importer sets it.
    {.id = "old_start",
     .name = "Vibrato starts at phase 0",
     .unit = "off/on",
     .min = 0,
     .max = 1,
     .initial = 0,
     .scaling = Scaling::numeric,
     .option = {.block = 0, .byte = 0, .bit = 0, .count = 1}},
}};

void Flanger::prepare(const PrepareInfo& info) {
    info_ = info;
    buffer_.resize(info.sample_rate / buffers_per_second);
    static_cast<void>(begin_again());
}

bool Flanger::begin_again() noexcept {
    buffer_.clear();
    position_ = 0;
    step_position_ = 0;
    restart_vibrato();
    if (values_[old_start] != 0) {
        vibrato_phase_ = 0;
    }
    moving_delay_ = values_[delay] << delay_bits;
    update_gains(0);
    return true;
}

unsigned Flanger::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) { render(segment, args.timing); });
    return 2;
}

void Flanger::handle(const Event& event) noexcept {
    if (event.type == EventType::controller) {
        set_controller(event.controller, event.value);
        update_gains(info_.smoothing_frames);
        if (event.controller == vibrato_unit) {
            step_position_ %= step_length(); // The time since the last step counts.
        } else if (event.controller == set_vibrato_phase) {
            vibrato_phase_ = static_cast<std::uint32_t>(
                FilterLfo::phase(values_[set_vibrato_phase], event.automation));
        }
    } else if (event.type == EventType::note_on) {
        restart_vibrato();
    } else if (event.type == EventType::stop) {
        // The delay goes on from where it is, as in the original.
        buffer_.clear();
        position_ = 0;
        step_position_ = 0;
        restart_vibrato();
        if (values_[old_start] != 0) {
            vibrato_phase_ = 0;
        }
    }
}

void Flanger::restart_vibrato() noexcept {
    vibrato_phase_ = static_cast<std::uint32_t>(FilterLfo::phase(values_[set_vibrato_phase]));
}

std::uint32_t Flanger::step_length() const noexcept {
    const auto rate = static_cast<std::uint32_t>(FilterLfo::rate(values_[vibrato_unit]));
    // With its own unit, each step has a whole number of frames.
    return values_[vibrato_unit] == FilterLfo::own ? info_.sample_rate / rate * frame_parts
                                                   : info_.sample_rate * (frame_parts / rate);
}

bool Flanger::advance_clock() noexcept {
    const std::uint32_t step = step_length();
    step_position_ += frame_parts;
    if (step_position_ < step) {
        return false;
    }
    step_position_ -= step;
    return true;
}

void Flanger::update_gains(std::uint32_t ramp_frames) noexcept {
    dry_gain_.set(values_[dry], ramp_frames);
    wet_gain_.set(values_[wet], ramp_frames);
}

std::int32_t Flanger::target_delay() const noexcept {
    std::int32_t vibrato = 0;
    if (values_[vibrato_type] == 0) {
        vibrato = half_sine[vibrato_phase_ >> 24U] * 2 - 256;
    } else {
        const std::int32_t value = half_sine[vibrato_phase_ >> 23U & 255U];
        vibrato = vibrato_phase_ >> 31U == 0 ? value : -value;
    }
    const std::int32_t depth = values_[vibrato_power];
    // The centre moves if the vibrato would leave the range.
    const std::int32_t center =
        std::clamp(values_[delay], shortest_delay + depth, longest_delay - depth);
    return center + vibrato * depth / 256;
}

void Flanger::render(const Segment& segment, const Timing& timing) noexcept {
    const auto memory = buffer_.open();
    const std::uint32_t size = buffer_.size();
    const auto back = [&](std::uint32_t frames) {
        return position_ >= frames ? position_ - frames : position_ + size - frames;
    };
    const auto feedback_gain = static_cast<float>(values_[feedback]);
    const auto step =
        values_[response] * 4 *
        static_cast<std::int32_t>((std::uint32_t{256} << delay_bits) / info_.sample_rate);
    const auto speed =
        values_[vibrato_unit] == FilterLfo::own
            ? static_cast<std::uint32_t>(values_[vibrato_speed]) << 20U // Of 4096 in a cycle.
            : static_cast<std::uint32_t>(FilterLfo::step_size(
                  values_[vibrato_unit], values_[vibrato_speed], timing, info_.sample_rate));
    std::int32_t target = target_delay();
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        const std::int32_t whole = moving_delay_ >> delay_bits;
        // The delay in frames, taken from steps of 1/32 of a unit.
        const std::uint64_t frames =
            static_cast<std::uint64_t>(moving_delay_ >> (delay_bits - step_bits)) * size;
        const auto near = back(static_cast<std::uint32_t>(frames >> frame_bits));
        const auto far = near == 0 ? size - 1 : near - 1;
        const auto far_weight = static_cast<float>(frames & ((1U << frame_bits) - 1)) /
                                static_cast<float>(1U << frame_bits);
        const float near_weight = 1.0F - far_weight;
        const float dry_gain = dry_gain_.next();
        const float wet_gain = wet_gain_.next();
        for (std::size_t c = 0; c < max_channels; ++c) {
            const float input = segment.inputs[c][i];
            const float delayed = memory[c][near] * near_weight + memory[c][far] * far_weight;
            float value = delayed * wet_gain / 256.0F;
            value += input * dry_gain / 256.0F;
            segment.outputs[c][i] = value;
            memory[c][position_] = input + without_denormals(delayed * feedback_gain / 256.0F);
        }
        if (++position_ >= buffer_.size()) {
            position_ = 0;
        }

        if (whole > target) {
            moving_delay_ -= step;
            if (moving_delay_ >> delay_bits < target) {
                moving_delay_ = target << delay_bits;
            }
        } else if (whole < target) {
            moving_delay_ += step;
            if (moving_delay_ >> delay_bits > target) {
                moving_delay_ = target << delay_bits;
            }
        }
        if (advance_clock()) {
            vibrato_phase_ += speed;
            target = target_delay();
        }
    }
}

} // namespace tracker::modules
