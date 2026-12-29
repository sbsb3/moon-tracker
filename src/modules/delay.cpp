// Ported from the SunVox 1.3b engine, psynth/psynths_delay.cpp.
// Copyright (C) 2002 - 2008 Alex Zolotov <nightradio@gmail.com>
// BSD-3-Clause; see THIRD_PARTY_NOTICES.md for the notice and PROVENANCE.md for the changes.
//
// The delay units, the multiplier, feedback, the all-pass filter and the delay of notes are later
// than that. They were written from the output of SunVox 2.1.4d; see docs/effect-modules.md.

#include "modules/delay.h"

#include "modules/delay_time.h"

#include <algorithm>
#include <new>

namespace tracker::modules {

namespace {

constexpr std::uint32_t own_unit = 16384; ///< Parts of a second.
constexpr std::uint32_t max_seconds = 60;
constexpr float full_feedback = 32768.0F;

} // namespace

constinit const std::array<ControllerInfo, Delay::controller_count> Delay::controller_info{{
    {"dry", "Dry", "", 0, 512, 256, Scaling::level, Scope::module, 1},
    {"wet", "Wet", "", 0, 512, 256, Scaling::level, Scope::module, 2},
    {.id = "delay_left",
     .name = "Delay left",
     .unit = "",
     .min = 0,
     .max = delay_time_maxima[0],
     .initial = 128,
     .sunvox_number = 3,
     .highest = highest_delay_time,
     .unit_maxima = delay_time_maxima,
     .unit_controller = unit},
    {.id = "delay_right",
     .name = "Delay right",
     .unit = "",
     .min = 0,
     .max = delay_time_maxima[0],
     .initial = 160,
     .sunvox_number = 4,
     .highest = highest_delay_time,
     .unit_maxima = delay_time_maxima,
     .unit_controller = unit},
    {"volume_left", "Volume left", "", 0, 256, 256, Scaling::level, Scope::module, 5},
    {"volume_right", "Volume right", "", 0, 256, 256, Scaling::level, Scope::module, 6},
    {"mono", "Mono", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 7},
    {"inverse", "Inverse amplitude", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 8},
    {"unit", "Delay unit", "s/16384, ms, Hz, tick, line, line/2, line/3, s/44100, s/48000, sample",
     0, 9, 0, Scaling::numeric, Scope::module, 9, true},
    {"multiplier", "Delay multiplier", "", 1, 15, 1, Scaling::numeric, Scope::module, 10},
    {"feedback", "Feedback", "", 0, 32768, 0, Scaling::level, Scope::module, 11},
    {"negative_feedback", "Negative feedback", "off/on", 0, 1, 0, Scaling::numeric, Scope::module,
     12},
    {"all_pass", "All-pass filter", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 13},
}};

void Delay::prepare(const PrepareInfo& info) {
    info_ = info;
    // Enough for every setting with this unit. The longest one is the lowest frequency.
    const auto kind = static_cast<DelayUnit>(values_[unit]);
    const std::uint64_t most = std::uint64_t{info.sample_rate} * max_seconds;
    std::uint64_t needed = most;
    if (!follows_tempo(kind)) {
        const auto setting =
            kind == DelayUnit::hertz
                ? 0
                : std::max({longest_setting(), values_[delay_left], values_[delay_right]});
        needed = delay_frames(kind, setting, own_unit, info.sample_rate, {}) *
                 static_cast<std::uint32_t>(controller_info[multiplier].max);
    }
    capacity_ = static_cast<std::uint32_t>(std::clamp<std::uint64_t>(needed, 1, most));
    memory_.reset(
        static_cast<float*>(std::calloc(std::size_t{capacity_} * max_channels, sizeof(float))));
    if (!memory_) {
        throw std::bad_alloc();
    }
    events_.prepare();
    static_cast<void>(begin_again());
}

bool Delay::begin_again() noexcept {
    size_ = 0;
    position_ = 0;
    filled_ = 0;
    events_.forget();
    update_gains(0);
    return true;
}

std::int32_t Delay::longest_setting() const noexcept {
    return delay_time_maxima[static_cast<std::size_t>(values_[unit])];
}

std::uint32_t Delay::length(std::int32_t setting, const Timing& timing) const noexcept {
    // A new unit that needs more room only counts in full after the next prepare().
    const auto frames = delay_frames(static_cast<DelayUnit>(values_[unit]), setting, own_unit,
                                     info_.sample_rate, timing) *
                        static_cast<std::uint32_t>(values_[multiplier]);
    return static_cast<std::uint32_t>(std::clamp<std::uint64_t>(frames, 1, capacity_));
}

void Delay::make_room(std::uint32_t frames, const Timing& timing) noexcept {
    if (frames > size_) {
        // All that the delays can reach without another unit, multiplier or tempo.
        size_ = std::max(frames, length(longest_setting(), timing));
        filled_ = std::min(filled_, position_);
    }
}

unsigned Delay::process(const ProcessArgs& args) noexcept {
    if (args.event_output == nullptr) {
        events_.forget();
    }
    for_each_segment(
        args,
        [&](const Event& event) {
            handle(event);
            if (args.event_output != nullptr) {
                events_.receive(event, *args.event_output);
            }
        },
        [&](const Segment& segment) {
            if (args.event_output != nullptr) {
                events_.advance(segment,
                                {.frames = length(values_[delay_left], args.timing),
                                 .wet = values_[wet],
                                 .volume = values_[volume_left],
                                 .feedback = values_[feedback]},
                                *args.event_output);
            }
            render(segment, args.timing);
        });
    return 2;
}

void Delay::handle(const Event& event) noexcept {
    if (event.type == EventType::controller) {
        take_change(event);
        update_gains(info_.smoothing_frames);
    } else if (event.type == EventType::stop) {
        position_ = 0;
        filled_ = 0;
    }
}

void Delay::update_gains(std::uint32_t ramp_frames) noexcept {
    dry_gain_.set(values_[dry], ramp_frames);
    wet_gain_[0].set(values_[wet] * values_[volume_left] / 256, ramp_frames);
    wet_gain_[1].set(values_[wet] * values_[volume_right] / 256, ramp_frames);
    sign_.set(values_[inverse] != 0 ? -1 : 1, ramp_frames);
    back_.set(values_[negative_feedback] != 0 ? -values_[feedback] : values_[feedback],
              ramp_frames);
}

void Delay::render(const Segment& segment, const Timing& timing) noexcept {
    const std::array<std::uint32_t, max_channels> delays{length(values_[delay_left], timing),
                                                         length(values_[delay_right], timing)};
    make_room(std::max(delays[0], delays[1]), timing);
    const std::array<float*, max_channels> memory{memory_.get(), memory_.get() + capacity_};
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        const float dry_gain = dry_gain_.next();
        const float sign = sign_.next();
        const float back = back_.next() / full_feedback;
        const float forward = values_[all_pass] != 0 ? back : 0.0F;
        for (std::size_t c = 0; c < max_channels; ++c) {
            const float input = segment.inputs[c][i];
            float delayed = 0.0F;
            if (delays[c] <= filled_) {
                const std::uint32_t from =
                    position_ >= delays[c] ? position_ - delays[c] : position_ + size_ - delays[c];
                delayed = memory[c][from] * sign;
            }
            const float stored = without_denormals(input + delayed * back);
            memory[c][position_] = stored;
            delayed -= stored * forward;
            segment.outputs[c][i] =
                delayed * wet_gain_[c].next() / 256.0F + input * dry_gain / 256.0F;
        }
        filled_ = std::min(filled_ + 1, size_);
        if (++position_ >= size_) {
            position_ = 0;
        }
    }
    if (values_[mono] != 0) {
        std::copy_n(segment.outputs[0], segment.frames, segment.outputs[1]);
    }
}

} // namespace tracker::modules
