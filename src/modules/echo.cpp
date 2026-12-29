// Ported from the SunVox 1.3b engine, psynth/psynths_echo.cpp.
// Copyright (C) 2002 - 2008 Alex Zolotov <nightradio@gmail.com>
// BSD-3-Clause; see THIRD_PARTY_NOTICES.md for the notice and PROVENANCE.md for the changes.
//
// The delay units, the filter and the length of the right channel's offset are later than that.
// They were written from the output of SunVox 2.1.4d; see docs/effect-modules.md.

#include "modules/echo.h"

#include "modules/delay_time.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace tracker::modules {

namespace {

constexpr std::uint32_t own_unit = 256; ///< Parts of a second.
constexpr std::uint32_t max_seconds = 4;
constexpr std::uint64_t full_offset = 32768;

} // namespace

constinit const std::array<ControllerInfo, Echo::controller_count> Echo::controller_info{{
    {"dry", "Dry", "", 0, 256, 256, Scaling::level, Scope::module, 1},
    {"wet", "Wet", "", 0, 256, 128, Scaling::level, Scope::module, 2},
    {"feedback", "Feedback", "", 0, 256, 128, Scaling::level, Scope::module, 3},
    {.id = "delay",
     .name = "Delay",
     .unit = "",
     .min = 0,
     .max = delay_time_maxima[0],
     .initial = 256,
     .sunvox_number = 4,
     .highest = highest_delay_time,
     .unit_maxima = delay_time_maxima,
     .unit_controller = unit},
    {"stereo", "Right channel offset", "off/on", 0, 1, 1, Scaling::numeric, Scope::module, 5},
    {"unit", "Delay unit", "s/256, ms, Hz, tick, line, line/2, line/3", 0, 6, 0, Scaling::numeric,
     Scope::module, 6},
    {"offset", "Offset length", "delay/32768", 0, 32768, 16384, Scaling::level, Scope::module, 7},
    {"filter", "Filter", "off/low-pass/high-pass", 0, 2, 0, Scaling::numeric, Scope::module, 8},
    {"filter_frequency", "Filter frequency", "Hz", 0, 22000, 2000, Scaling::level, Scope::module,
     9},
}};

void Echo::prepare(const PrepareInfo& info) {
    info_ = info;
    buffer_.resize(info.sample_rate * max_seconds);
    static_cast<void>(begin_again());
}

bool Echo::begin_again() noexcept {
    buffer_.clear();
    position_ = 0;
    low_ = {};
    update_gains(0);
    return true;
}

unsigned Echo::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) { render(segment, args.timing); });
    return 2;
}

void Echo::handle(const Event& event) noexcept {
    if (event.type == EventType::controller) {
        take_change(event);
        update_gains(info_.smoothing_frames);
    } else if (event.type == EventType::stop) {
        buffer_.clear();
        position_ = 0;
        low_ = {};
    }
}

void Echo::update_gains(std::uint32_t ramp_frames) noexcept {
    dry_gain_.set(values_[dry], ramp_frames);
    wet_gain_.set(values_[wet], ramp_frames);
    // A one-pole filter.
    filter_step_ = static_cast<float>(
        1.0 - std::exp(-2.0 * std::numbers::pi * values_[filter_frequency] / info_.sample_rate));
}

void Echo::render(const Segment& segment, const Timing& timing) noexcept {
    const auto memory = buffer_.open();
    const auto size = static_cast<std::uint32_t>(
        std::clamp<std::uint64_t>(delay_frames(static_cast<DelayUnit>(values_[unit]),
                                               values_[delay], own_unit, info_.sample_rate, timing),
                                  1, buffer_.size()));
    // How long the right channel's sound waits before its first echo.
    const auto right_offset = static_cast<std::uint32_t>(
        std::uint64_t{size} * static_cast<std::uint32_t>(values_[offset]) / full_offset);
    const auto feedback_gain = static_cast<float>(values_[feedback]);
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        const float dry_gain = dry_gain_.next();
        const float wet_gain = wet_gain_.next();
        for (std::size_t c = 0; c < max_channels; ++c) {
            const float input = segment.inputs[c][i];
            float& stored = memory[c][position_];
            if (values_[filter] != 0) {
                low_[c] = without_denormals(low_[c] + (stored - low_[c]) * filter_step_);
                stored = values_[filter] == low_pass ? low_[c] : stored - low_[c];
            }
            float value = stored * wet_gain / 256.0F;
            value += input * dry_gain / 256.0F;
            segment.outputs[c][i] = value;

            stored = without_denormals(stored * feedback_gain / 256.0F);
            // After a change of the length, the position can be behind the end.
            std::uint32_t to = position_;
            if (c == 1 && values_[stereo] != 0) {
                to += right_offset;
                if (to >= size) {
                    to -= size;
                }
            }
            memory[c][to] += input;
        }
        if (++position_ >= size) {
            position_ = 0;
        }
    }
}

} // namespace tracker::modules
