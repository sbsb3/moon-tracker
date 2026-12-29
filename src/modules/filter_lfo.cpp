// Written from the output of SunVox 2.1.4d; see docs/filter-pro.md.

#include "modules/filter_lfo.h"

#include "modules/sine_table.h"

#include <algorithm>
#include <cmath>

namespace tracker::modules {

namespace {

constexpr std::uint64_t whole_cycle = std::uint64_t{1} << 32U;

} // namespace

std::uint64_t FilterLfo::step_size(std::int32_t unit, std::int32_t frequency, const Timing& timing,
                                   std::uint32_t sample_rate) noexcept {
    const double value = frequency;
    const double steps = rate(unit); // In a second.
    const double tick = timing.tick_length / 256.0 / sample_rate * steps;
    const double line = tick * timing.ticks_per_line;
    double cycles = 0.0;
    // A frequency of zero stands still.
    if (value > 0) {
        switch (unit) {
        case Unit::own:
            cycles = value / 8192.0;
            break;
        case Unit::milliseconds:
            cycles = 1000.0 / (value * steps);
            break;
        case Unit::hertz:
            cycles = value / steps;
            break;
        case Unit::tick:
            cycles = 1.0 / (tick * value);
            break;
        case Unit::line:
            cycles = 1.0 / (line * value);
            break;
        case Unit::half_line:
            cycles = 2.0 / (line * value);
            break;
        default:
            cycles = 3.0 / (line * value);
            break;
        }
    }
    // Only the part of a cycle counts. Rounding up makes a position that the steps should
    // reach exactly be reached.
    return static_cast<std::uint64_t>(
        std::ceil((cycles - std::floor(cycles)) * static_cast<double>(whole_cycle)));
}

void FilterLfo::prepare(std::uint64_t seed, std::uint64_t phase, std::int32_t waveform) noexcept {
    random_ = Random(seed);
    half_ = static_cast<std::uint32_t>(phase >> 31U) & 1U;
    noise_ = static_cast<std::int32_t>(random_.below(511)) - 255;
    restart(phase, waveform);
}

void FilterLfo::restart(std::uint64_t phase, std::int32_t waveform) noexcept {
    phase_ = phase;
    sample(phase, waveform);
}

void FilterLfo::step(std::int32_t unit, std::int32_t frequency, std::int32_t waveform,
                     const Timing& timing, std::uint32_t sample_rate) noexcept {
    sample(phase_, waveform);
    phase_ += step_size(unit, frequency, timing, sample_rate);
}

void FilterLfo::sample(std::uint64_t phase, std::int32_t waveform) noexcept {
    shown_ = phase;
    const auto position = static_cast<std::uint32_t>(phase >> 23U) & 511U; // Of 512 in a cycle.
    const std::uint32_t half = position >> 8U;
    if (half != half_) {
        half_ = half;
        noise_ = static_cast<std::int32_t>(random_.below(511)) - 255;
    }
    const auto step = static_cast<std::int32_t>(position);
    switch (waveform) {
    case sine:
        value_ = half_sine[position & 255U] * (half == 0 ? 1 : -1);
        break;
    case saw:
        value_ = std::min(step - 255, 255);
        break;
    case falling_saw:
        value_ = std::max(255 - step, -255);
        break;
    case square:
        value_ = half == 0 ? 255 : -255;
        break;
    default:
        value_ = noise_;
        break;
    }
}

} // namespace tracker::modules
