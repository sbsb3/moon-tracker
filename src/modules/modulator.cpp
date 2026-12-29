// Written from the user manual and the output of SunVox 2.1.4d; see docs/modulator.md.

#include "modules/modulator.h"

#include <cmath>

namespace tracker::modules {

namespace {

/// The longest delay of each setting, in milliseconds.
constexpr std::array<std::uint32_t, 10> delays{40,   80,   200,  500,   1000,
                                               2000, 4000, 8000, 16000, 32000};

/// A sample as the bitwise types see it.
std::int32_t to_int16(float value) noexcept {
    const float scaled = value * 32768.0F;
    if (!(scaled > -32768.0F)) {
        return -32768;
    }
    return scaled < 32767.0F ? static_cast<std::int32_t>(scaled) : 32767;
}

/// Applies one modulator, for every type that doesn't move the carrier in time.
float combine(std::int32_t kind, float carrier, float modulator) noexcept {
    switch (kind) {
    case Modulator::amplitude:
        return carrier * modulator;
    case Modulator::add:
        return carrier + modulator;
    case Modulator::subtract:
        return carrier - modulator;
    case Modulator::minimum:
        return std::min(carrier, modulator);
    case Modulator::maximum:
        return std::max(carrier, modulator);
    case Modulator::bit_and:
        return from_int16(to_int16(carrier) & to_int16(modulator));
    case Modulator::bit_xor:
        return from_int16(to_int16(carrier) ^ to_int16(modulator));
    case Modulator::quieter:
        return std::fabs(modulator) < std::fabs(carrier) ? modulator : carrier;
    default:
        return std::fabs(modulator) > std::fabs(carrier) ? modulator : carrier;
    }
}

} // namespace

constinit const std::array<ControllerInfo, Modulator::controller_count> Modulator::controller_info{{
    {"volume", "Volume", "", 0, 512, 256, Scaling::level, Scope::module, 1},
    {"type", "Modulation type",
     "amplitude/phase/absolute phase/add/subtract/min/max/and/xor/quieter/louder", 0, 10, 0,
     Scaling::numeric, Scope::module, 2},
    {"mono", "Channels", "stereo/mono", 0, 1, 0, Scaling::numeric, Scope::module, 3},
    {"max_delay", "Max PM delay", "40ms/80ms/0.2s/0.5s/1s/2s/4s/8s/16s/32s", 0, 9, 0,
     Scaling::numeric, Scope::module, 4, true},
    {"interpolation", "PM interpolation", "off/linear/spline", 0, 2, 1, Scaling::numeric,
     Scope::module, 5},
}};

std::uint32_t Modulator::length(std::int32_t setting) const noexcept {
    const std::uint64_t milliseconds = delays[static_cast<std::size_t>(setting)];
    return static_cast<std::uint32_t>(info_.sample_rate * milliseconds / 1000);
}

void Modulator::prepare(const PrepareInfo& info) {
    info_ = info;
    // Room for the frames around the longest delay that a spline reads.
    buffer_.resize(length(values_[max_delay]) + 4);
    static_cast<void>(begin_again());
}

bool Modulator::begin_again() noexcept {
    buffer_.clear();
    position_ = 0;
    volume_.set(values_[volume], 0);
    return true;
}

void Modulator::handle(const Event& event) noexcept {
    if (event.type == EventType::controller) {
        set_controller(event.controller, event.value);
        volume_.set(values_[volume], info_.smoothing_frames);
    } else if (event.type == EventType::stop) {
        buffer_.clear();
        position_ = 0;
    }
}

unsigned Modulator::process(const ProcessArgs& args) noexcept {
    // Links that were removed leave gaps.
    std::array<InputLink, max_input_links> found{};
    std::size_t count = 0;
    for (const auto& link : args.links) {
        if (link[0] != nullptr && count < found.size()) {
            found[count++] = link;
        }
    }
    const auto sources = std::span(found).first(count);
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) { render(segment, sources); });
    return 2;
}

float Modulator::read(const float* channel, double delay) const noexcept {
    const std::uint32_t size = buffer_.size();
    const auto whole = static_cast<std::uint32_t>(delay);
    const auto part = static_cast<float>(delay - whole);
    const auto at = [&](std::uint32_t ago) { return channel[(position_ + size - ago) % size]; };
    const float here = at(whole);
    if (values_[interpolation] == none || part == 0.0F) {
        return here;
    }
    const float older = at(whole + 1);
    if (values_[interpolation] == linear) {
        return here + (older - here) * part;
    }
    // Catmull-Rom. There is nothing newer than this frame.
    const float newer = at(whole == 0 ? 0 : whole - 1);
    const float oldest = at(whole + 2);
    const float a = 0.5F * (oldest - newer) + 1.5F * (here - older);
    const float b = newer - 2.5F * here + 2.0F * older - 0.5F * oldest;
    const float c = 0.5F * (older - newer);
    return ((a * part + b) * part + c) * part + here;
}

void Modulator::render(const Segment& segment, std::span<const InputLink> sources) noexcept {
    const auto buffer = buffer_.open();
    const std::uint32_t size = buffer_.size();
    const std::int32_t kind = values_[type];
    const bool delayed = kind == phase || kind == phase_absolute;
    const std::size_t channels = values_[mono] != 0 ? 1 : max_channels;
    // A new setting that needs more room only counts after the next prepare().
    const double longest = std::min(length(values_[max_delay]), size - 4) - 1.0;
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        const std::uint32_t frame = segment.offset + i;
        const float level = static_cast<float>(volume_.next()) / 256.0F;
        // The delay line only takes in sound, and moves on, while a type uses it. Both channels
        // are written, so that leaving mono finds no old sound.
        for (std::size_t c = 0; delayed && c < max_channels; ++c) {
            buffer[c][position_] = sources.empty() ? 0.0F : sources[0][c][frame];
        }
        for (std::size_t c = 0; c < channels; ++c) {
            float value = sources.empty() ? 0.0F : sources[0][c][frame];
            if (sources.size() > 1 && delayed) {
                // The modulators are added up, and say how far back to look.
                double sum = 0.0;
                for (const auto& source : sources.subspan(1)) {
                    sum += source[c][frame];
                }
                double share = kind == phase ? (1.0 + sum) / 2.0 : std::fabs(sum);
                share = share > 0.0 ? std::min(share, 1.0) : 0.0; // Also turns NaN into 0.
                value = read(buffer[c], share * longest);
            } else {
                // One after the other: each works on what the one before made.
                for (std::size_t s = 1; s < sources.size(); ++s) {
                    value = combine(kind, value, sources[s][c][frame]);
                }
            }
            segment.outputs[c][i] = value * level;
        }
        if (delayed) {
            position_ = position_ + 1 == size ? 0 : position_ + 1;
        }
    }
    if (channels == 1) {
        std::copy_n(segment.outputs[0], segment.frames, segment.outputs[1]);
    }
}

} // namespace tracker::modules
