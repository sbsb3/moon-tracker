// Ported from the SunVox 1.3b engine, psynth/psynths_loop.cpp.
// Copyright (C) 2002 - 2008 Alex Zolotov <nightradio@gmail.com>
// BSD-3-Clause; see THIRD_PARTY_NOTICES.md for the notice and PROVENANCE.md for the changes.
//
// The ping-pong mode, the units, notes and the way back to recording are later than that. They were
// written from the output of SunVox 2.1.4d; see docs/effect-modules.md.

#include "modules/loop.h"

#include <algorithm>
#include <new>

namespace tracker::modules {

namespace {

constexpr std::uint32_t fades_per_second = 1000;
constexpr std::int32_t endless = 128; ///< Of the repeats.

enum Unit : std::uint8_t { line_128, line, half_line, third_of_line, tick, milliseconds, hertz };

/// Where automation of the length ends, by its unit.
constexpr std::array<std::int32_t, 7> length_maxima{256, 8192, 8192, 8192, 8192, 8192, 8192};

} // namespace

constinit const std::array<ControllerInfo, Loop::controller_count> Loop::controller_info{{
    {"volume", "Volume", "", 0, 256, 256, Scaling::level, Scope::module, 1},
    {.id = "delay",
     .name = "Length",
     .unit = "",
     .min = 0,
     .max = length_maxima[0],
     .initial = 256,
     .sunvox_number = 2,
     .highest = length_maxima[1],
     .unit_maxima = length_maxima,
     .unit_controller = unit,
     .fixed_range_controller = old_range,
     .fixed_max = length_maxima[0]},
    {"stereo", "Stereo", "off/on", 0, 1, 1, Scaling::numeric, Scope::module, 3},
    {"repeats", "Repeats (128: endless)", "", 0, endless, 0, Scaling::numeric, Scope::module, 4},
    {"mode", "Mode", "forward/ping-pong", 0, 1, 0, Scaling::numeric, Scope::module, 5},
    {"unit", "Length unit", "line/128, line, line/2, line/3, tick, ms, Hz", 0, 6, 0,
     Scaling::numeric, Scope::module, 6},
    {"max_buffer", "Longest length", "s", 1, 240, 4, Scaling::numeric, Scope::module, 7, true},
    {"on_note", "On a note", "record/repeat", 0, 1, 0, Scaling::numeric, Scope::module, 8},
    // Not a setting of SunVox: it looks at the version of the song. The importer sets it.
    {.id = "old_range",
     .name = "Length up to 256",
     .unit = "off/on",
     .min = 0,
     .max = 1,
     .initial = 0,
     .scaling = Scaling::numeric,
     .option = {.block = 0, .byte = 0, .bit = 0, .count = 1}},
}};

void Loop::prepare(const PrepareInfo& info) {
    info_ = info;
    capacity_ = std::max(info.sample_rate * static_cast<std::uint32_t>(values_[max_buffer]), 1U);
    memory_.reset(
        static_cast<float*>(std::calloc(std::size_t{capacity_} * max_channels, sizeof(float))));
    if (!memory_) {
        throw std::bad_alloc();
    }
    static_cast<void>(begin_again());
}

bool Loop::begin_again() noexcept {
    filled_ = 0;
    fade_in_ = false;
    restart();
    gain_.set(values_[volume], 0);
    return true;
}

void Loop::restart() noexcept {
    position_ = 0;
    repeat_ = 0;
}

unsigned Loop::process(const ProcessArgs& args) noexcept {
    bool audible = false;
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) { audible = render(segment, args.timing) || audible; });
    return audible ? 2 : 0;
}

void Loop::handle(const Event& event) noexcept {
    if (event.type == EventType::controller) {
        take_change(event);
        gain_.set(values_[volume], info_.smoothing_frames);
        if (event.controller == repeats) {
            restart();
        }
    } else if (event.type == EventType::note_on) {
        if (values_[on_note] == 0) {
            restart();
        } else {
            position_ = 0;
        }
    } else if (event.type == EventType::stop) {
        filled_ = 0;
        fade_in_ = false;
        restart();
    }
}

std::uint32_t Loop::length(const Timing& timing) const noexcept {
    const auto value = static_cast<std::uint64_t>(values_[delay]);
    const std::uint64_t rate = info_.sample_rate;
    const std::uint64_t ticks = std::uint64_t{timing.tick_length};
    const std::uint64_t lines = ticks * timing.ticks_per_line;
    std::uint64_t frames = 0;
    switch (values_[unit]) {
    case line_128:
        frames = lines * value / (256 * 128);
        break;
    case line:
        frames = lines * value / 256;
        break;
    case half_line:
        frames = lines * value / (256 * 2);
        break;
    case third_of_line:
        frames = lines * value / (256 * 3);
        break;
    case tick:
        frames = ticks * value / 256;
        break;
    case milliseconds:
        frames = rate * value / 1000;
        break;
    case hertz:
        frames = rate / std::max<std::uint64_t>(value, 1);
        break;
    default:
        break;
    }
    return static_cast<std::uint32_t>(std::clamp<std::uint64_t>(frames, 1, capacity_));
}

bool Loop::render(const Segment& segment, const Timing& timing) noexcept {
    const std::array<float*, max_channels> memory{memory_.get(), memory_.get() + capacity_};
    const std::uint32_t size = length(timing);
    const std::uint32_t fade = std::min(info_.sample_rate / fades_per_second, size / 2);
    position_ %= size; // It can be behind the end of a shorter length.
    const auto recorded = [&](std::size_t c, std::uint32_t place) {
        return place < filled_ ? memory[c][place] : 0.0F;
    };
    bool audible = false;
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        // At zero volume the loop stands still.
        if (gain_.off()) {
            for (auto* output : segment.outputs) {
                std::fill_n(output + i, segment.frames - i, 0.0F);
            }
            break;
        }
        audible = true;
        const float gain = gain_.next();
        const bool recording = repeat_ == 0;
        // A recording begins with the first sound.
        if (recording && position_ == 0 && segment.inputs[0][i] == 0.0F &&
            segment.inputs[1][i] == 0.0F) {
            segment.outputs[0][i] = 0.0F;
            segment.outputs[1][i] = 0.0F;
            continue;
        }
        const bool ping_pong = values_[mode] != 0;
        const bool backward = !recording && ping_pong && repeat_ % 2 != 0;
        const std::uint32_t place = backward ? size - 1 - position_ : position_;
        const bool fading = position_ < fade && (recording ? fade_in_ : !ping_pong);
        const auto level = static_cast<float>(fading ? (position_ << 8U) / fade : 256U) / 256.0F;
        for (std::size_t c = 0; c < max_channels; ++c) {
            float value = 0.0F;
            if (recording) {
                value = segment.inputs[c][i];
                memory[c][position_] = value;
            } else {
                value = recorded(c, place);
            }
            if (fading) {
                // Starts from the last sample, so that the jump doesn't click.
                const float from = recording ? last_[c] : recorded(c, size - 1);
                value = value * level + from * (1.0F - level);
            }
            if (!recording) {
                last_[c] = value;
            }
            segment.outputs[c][i] = value * gain / 256.0F;
        }
        if (recording) {
            filled_ = std::max(filled_, position_ + 1);
        }
        if (++position_ >= size) {
            position_ = 0;
            if (repeat_ < values_[repeats]) {
                // Endless repeats only alternate between the two directions.
                repeat_ = repeat_ >= endless - 1 ? endless - 2 : repeat_ + 1;
                fade_in_ = false;
            } else {
                fade_in_ = repeat_ != 0;
                repeat_ = 0;
            }
        }
    }
    if (values_[stereo] == 0) {
        std::copy_n(segment.outputs[0], segment.frames, segment.outputs[1]);
    }
    return audible;
}

} // namespace tracker::modules
