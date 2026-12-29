// Written from the output of SunVox 2.1.4d; see docs/effect-modules.md.

#include "modules/lfo.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace tracker::modules {

namespace {

constexpr double whole_cycle = 18446744073709551616.0; // 2^64
constexpr std::uint64_t quarter_cycle = std::uint64_t{1} << 62U;

/// The frequency of note 0, as elsewhere in SunVox.
constexpr double lowest_note = 16.333984375;

enum Unit : std::uint8_t {
    hertz_64,
    milliseconds,
    hertz,
    tick,
    line,
    half_line,
    third_of_line,
    note,
    note_100
};

/// Where automation of the frequency begins and ends, by its unit.
constexpr std::array<std::int32_t, 9> frequency_minima{1, 1, 1, 1, 1, 1, 1, 0, 0};
constexpr std::array<std::int32_t, 9> frequency_maxima{256, 4000, 16384, 256,  256,
                                                       256, 256,  256,   25600};

double position(std::uint64_t phase) noexcept { return static_cast<double>(phase) / whole_cycle; }

/// A sine as SunVox's table has it, with 512 steps in a cycle and 16 bits.
double table_cosine(std::uint64_t step) noexcept {
    const double angle = static_cast<double>(step & 511U) * (2.0 * std::numbers::pi / 512.0);
    return std::trunc(std::cos(angle) * 32767.0) / 32768.0;
}

/// Hides the jump at an edge: goes from one level to another in 1/256 of a cycle.
double cross(double from, double to, double since_edge) noexcept {
    return from + (to - from) * std::min(since_edge * 256.0, 1.0);
}

} // namespace

constinit const std::array<ControllerInfo, Lfo::controller_count> Lfo::controller_info{{
    {"volume", "Volume", "", 0, 512, 256, Scaling::level, Scope::module, 1},
    {"type", "Type", "amplitude/panning", 0, 1, 0, Scaling::numeric, Scope::module, 2},
    {"power", "Amplitude", "", 0, 256, 256, Scaling::level, Scope::module, 3},
    {.id = "frequency",
     .name = "Frequency",
     .unit = "",
     .min = 0,
     .max = frequency_maxima[0],
     .initial = 256,
     .sunvox_number = 4,
     .highest = frequency_maxima[8],
     .unit_maxima = frequency_maxima,
     .unit_controller = frequency_unit,
     .unit_minima = frequency_minima,
     .fixed_range_controller = old_range,
     .fixed_min = 1,
     .fixed_max = 2048},
    {"shape", "Waveform", "sine/square/sine 2/saw/falling saw/random/triangle/smooth random", 0, 7,
     0, Scaling::numeric, Scope::module, 5},
    {"set_phase", "Set phase", "", 0, 256, 0, Scaling::level, Scope::module, 6},
    {"mono", "Channels", "stereo/mono", 0, 1, 0, Scaling::numeric, Scope::module, 7},
    {"frequency_unit", "Frequency unit",
     "Hz/64, ms, Hz, tick, line, line/2, line/3, note, note/100", 0, 8, 0, Scaling::numeric,
     Scope::module, 8},
    {"duty_cycle", "Duty cycle", "", 0, 256, 128, Scaling::level, Scope::module, 9},
    {"generator", "Generator", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 10},
    {"frequency_scale", "Frequency scale", "%", 0, 200, 100, Scaling::level, Scope::module, 11},
    {"smooth", "Smooth transitions", "off/on", 0, 1, 1, Scaling::numeric, Scope::module, 12},
    {"sine_quality", "Sine quality", "auto/low/middle/high", 0, 3, 0, Scaling::numeric,
     Scope::module, 13},
    {.id = "transpose",
     .name = "Transpose",
     .unit = "semitones",
     .min = 0,
     .max = 256,
     .initial = 128,
     .scaling = Scaling::numeric,
     .sunvox_number = 14,
     .zero = 128},
    {.id = "finetune",
     .name = "Finetune",
     .unit = "1/256 semitone",
     .min = 0,
     .max = 512,
     .initial = 256,
     .sunvox_number = 15,
     .zero = 256},
    // Not a setting of SunVox: it looks at the version of the song. The importer sets it.
    {.id = "old_range",
     .name = "Frequency from 1 to 2048",
     .unit = "off/on",
     .min = 0,
     .max = 1,
     .initial = 0,
     .scaling = Scaling::numeric,
     .option = {.block = 0, .byte = 0, .bit = 0, .count = 1}},
}};

void Lfo::prepare(const PrepareInfo& info) {
    info_ = info;
    static_cast<void>(begin_again());
}

bool Lfo::begin_again() noexcept {
    random_ = Random(info_.seed);
    // SunVox draws its first number only when the second cycle begins.
    drawn_before_ = 0.0;
    drawn_ = 0.0;
    gain_.set(values_[volume], 0);
    depth_.set(values_[power], 0);
    restart();
    return true;
}

double Lfo::draw() noexcept { return random_.below(32768) / 32768.0; }

void Lfo::restart() noexcept {
    phase_ = static_cast<std::uint64_t>(values_[set_phase]) << 56U; // 256 is a whole cycle.
}

unsigned Lfo::process(const ProcessArgs& args) noexcept {
    bool audible = false;
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) { audible = render(segment, args.timing) || audible; });
    return audible ? 2 : 0;
}

void Lfo::handle(const Event& event) noexcept {
    switch (event.type) {
    case EventType::controller:
        take_change(event);
        gain_.set(values_[volume], info_.smoothing_frames);
        depth_.set(values_[power], info_.smoothing_frames);
        if (event.controller == set_phase) {
            if (event.automation >= 0) {
                phase_ = static_cast<std::uint64_t>(event.automation >> 6) << 55U; // 512 steps.
            } else {
                restart();
            }
        }
        break;
    case EventType::note_on:
    case EventType::stop:
        restart();
        break;
    default:
        break;
    }
}

std::uint64_t Lfo::step_size(const Timing& timing) const noexcept {
    const double rate = info_.sample_rate;
    const std::int32_t unit = values_[frequency_unit];
    // Only notes can have the number 0.
    const double value = unit >= note ? values_[frequency] : std::max(values_[frequency], 1);
    const double tick_length = timing.tick_length / 256.0;
    const double line_length = tick_length * timing.ticks_per_line;
    double cycles = 0.0; // In a frame.
    switch (unit) {
    case hertz_64:
        cycles = value / (64.0 * rate);
        break;
    case milliseconds:
        cycles = 1000.0 / (value * rate);
        break;
    case hertz:
        cycles = value / rate;
        break;
    case tick:
        cycles = 1.0 / (tick_length * value);
        break;
    case line:
        cycles = 1.0 / (line_length * value);
        break;
    case half_line:
        cycles = 2.0 / (line_length * value);
        break;
    case third_of_line:
        cycles = 3.0 / (line_length * value);
        break;
    case note:
        cycles = lowest_note * std::exp2(value / 12.0) / rate;
        break;
    default:
        cycles = lowest_note * std::exp2(value / 1200.0) / rate;
        break;
    }
    // SunVox stops at half the sample rate here as well as in the end.
    cycles = std::min(cycles, 0.5);
    const auto& infos = controller_info;
    const double semitones = values_[transpose] - infos[transpose].zero +
                             (values_[finetune] - infos[finetune].zero) / 256.0;
    if (semitones != 0.0) {
        cycles *= std::exp2(semitones / 12.0);
    }
    cycles *= values_[frequency_scale] / 100.0;
    // Rounded down, so that an edge that lies on a frame comes just after it, as in SunVox.
    constexpr double steps = 281474976710656.0; // 2^48
    return static_cast<std::uint64_t>(std::min(cycles, 0.5) * steps) << 16U;
}

double Lfo::sine_wave(std::uint64_t phase) const noexcept {
    constexpr unsigned step_bits = 55; // Of 512 steps.
    double cosine = 0.0;
    switch (values_[sine_quality]) {
    case 1:
        cosine = table_cosine(phase >> step_bits);
        break;
    case 2: {
        const auto step = phase >> step_bits;
        const double first = table_cosine(step);
        const double part = position(phase << (64U - step_bits));
        cosine = first + (table_cosine(step + 1) - first) * part;
        break;
    }
    default:
        cosine = std::cos(position(phase) * 2.0 * std::numbers::pi);
        break;
    }
    return (1.0 - cosine) / 2.0;
}

double Lfo::wave(std::uint64_t phase) const noexcept {
    const double x = position(phase);
    const bool soft = values_[smooth] != 0;
    switch (values_[shape]) {
    case square: {
        // Both parts of the cycle are long enough for the way between them.
        const double edge = std::clamp(values_[duty_cycle], 1, 254) / 256.0;
        if (x < edge) {
            return soft ? cross(1.0, 0.0, x) : 0.0;
        }
        return soft ? cross(0.0, 1.0, x - edge) : 1.0;
    }
    case saw:
        return soft ? cross(1.0, x, x) : x;
    case falling_saw:
        return soft ? cross(0.0, 1.0 - x, x) : 1.0 - x;
    case random:
        return soft ? cross(drawn_before_, drawn_, x) : drawn_;
    case triangle:
        return std::fabs(1.0 - 2.0 * x);
    case smooth_random:
        return drawn_before_ + (drawn_ - drawn_before_) * x;
    default:
        return sine_wave(phase);
    }
}

bool Lfo::render(const Segment& segment, const Timing& timing) noexcept {
    const auto step = step_size(timing);
    const bool panning = values_[type] != 0 && values_[mono] == 0;
    bool audible = false;
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        const auto level = [&](double height, double gain, double depth) {
            return static_cast<float>(gain * (1.0 - depth * (1.0 - height)));
        };
        // Without a volume, only the cycles go on.
        if (gain_.off()) {
            segment.outputs[0][i] = 0.0F;
            segment.outputs[1][i] = 0.0F;
            static_cast<void>(depth_.next());
        } else {
            audible = true;
            const double gain = gain_.next() / 256.0;
            const double depth = depth_.next() / 256.0;
            const double height = wave(phase_);
            const float left = level(height, gain, depth);
            float right = left;
            if (panning) {
                // The first sine is that of old versions, whose right channel is a quarter of a
                // cycle ahead. The others are upside down there.
                right = level(values_[shape] == half_sine_wave ? wave(phase_ + quarter_cycle)
                                                               : 1.0 - height,
                              gain, depth);
            }
            if (values_[generator] != 0) {
                segment.outputs[0][i] = left;
                segment.outputs[1][i] = right;
            } else {
                const float second = segment.inputs[values_[mono] != 0 ? 0 : 1][i];
                segment.outputs[0][i] = segment.inputs[0][i] * left;
                segment.outputs[1][i] = second * right;
            }
        }
        phase_ += step;
        if (phase_ < step) { // A new cycle.
            drawn_before_ = drawn_;
            drawn_ = draw();
        }
    }
    return audible;
}

} // namespace tracker::modules
