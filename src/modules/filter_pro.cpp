// Written from the user manual and the output of SunVox 2.1.4d; see docs/filter-pro.md. The
// biquads are those of Robert Bristow-Johnson's Audio EQ Cookbook, written anew.

#include "modules/filter_pro.h"

#include <cmath>
#include <numbers>

namespace tracker::modules {

namespace {

constexpr double highest_frequency = 22000.0;
/// Keeps the filters stable. A low-pass filter is silent there, as at 0 Hz.
constexpr double lowest_frequency = 0.001;
constexpr double lowest_q = 0.00001;
/// Settings move this often.
constexpr std::int32_t response_rate = 200;
constexpr std::int32_t immediate = 1000; ///< The response at which nothing moves gradually.

double without_denormals_64(double value) noexcept {
    return std::fabs(value) < 1.0e-30 ? 0.0 : value;
}

/// Moves a controller value. It gets at least one unit nearer each time.
void approach(double& value, double target, double share) noexcept {
    const double distance = target - value;
    if (std::fabs(distance) <= 1.0) {
        value = target;
    } else {
        value += std::copysign(std::max(std::fabs(distance) * share, 1.0), distance);
    }
}

} // namespace

constinit const std::array<ControllerInfo, FilterPro::controller_count> FilterPro::controller_info{{
    {"volume", "Volume", "", 0, 32768, 32768, Scaling::level, Scope::module, 1},
    {"type", "Type",
     "low-pass/high-pass/band-pass/band-pass, constant peak/notch/all-pass/peaking/low shelf/"
     "high shelf/low-pass 6 dB/high-pass 6 dB",
     0, 10, 0, Scaling::numeric, Scope::module, 2},
    {"frequency", "Frequency", "Hz", 0, 22000, 22000, Scaling::level, Scope::module, 3},
    {"finetune", "Frequency finetune", "Hz/1000", 0, 2000, 1000, Scaling::level, Scope::module, 4,
     false, 1000},
    {"frequency_scale", "Frequency scale", "%", 0, 200, 100, Scaling::level, Scope::module, 5},
    {"exponential", "Exponential frequency", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 6},
    {"q", "Q", "", 0, 32768, 16384, Scaling::level, Scope::module, 7},
    {"gain", "Gain", "", 0, 32768, 16384, Scaling::level, Scope::module, 8, false, 16384},
    {"rolloff", "Roll-off", "12 dB/24 dB/36 dB/48 dB/60 dB/72 dB/84 dB/96 dB", 0, 7, 0,
     Scaling::numeric, Scope::module, 9},
    {"response", "Response", "", 0, 1000, 250, Scaling::level, Scope::module, 10},
    {"mode", "Mode", "stereo/mono/stereo smooth/mono smooth", 0, 3, 0, Scaling::numeric,
     Scope::module, 11},
    {"mix", "Mix", "", 0, 32768, 32768, Scaling::level, Scope::module, 12},
    {"lfo_frequency", "LFO frequency", "", 0, 1024, 8, Scaling::level, Scope::module, 13},
    {"lfo_amplitude", "LFO amplitude", "", 0, 32768, 0, Scaling::level, Scope::module, 14},
    {"lfo_waveform", "LFO waveform", FilterLfo::waveform_names, 0, 4, 0, Scaling::numeric,
     Scope::module, 15},
    {"set_lfo_phase", "Set LFO phase", "", 0, 256, 0, Scaling::level, Scope::module, 16},
    {"lfo_frequency_unit", "LFO frequency unit", FilterLfo::unit_names, 0, 6, 0, Scaling::numeric,
     Scope::module, 17},
}};

void FilterPro::prepare(const PrepareInfo& info) {
    info_ = info;
    static_cast<void>(begin_again());
}

bool FilterPro::begin_again() noexcept {
    response_clock_.reset(info_.sample_rate);
    response_clock_.set_rate(response_rate);
    lfo_clock_.reset(info_.sample_rate);
    lfo_clock_.set_rate(FilterLfo::rate(values_[lfo_frequency_unit]));
    now_ = target();
    lfo_.prepare(info_.seed, FilterLfo::phase(values_[set_lfo_phase]), values_[lfo_waveform]);
    clear();
    hertz_ = cutoff();
    current_.coefficients = design(hertz_);
    return true;
}

std::size_t FilterPro::stages() const noexcept {
    const std::int32_t kind = values_[type];
    return kind >= peaking && kind <= high_shelf ? 1U
                                                 : static_cast<std::size_t>(values_[rolloff]) + 1U;
}

FilterPro::Glide FilterPro::target() const noexcept {
    double hertz = values_[frequency] + (values_[finetune] - 1000) / 1000.0;
    if (values_[exponential] != 0) {
        hertz = hertz * std::fabs(hertz) / highest_frequency;
    }
    hertz = std::clamp(hertz * values_[frequency_scale] / 100.0, 0.0, highest_frequency);
    return {static_cast<double>(values_[volume]), hertz, static_cast<double>(values_[q]),
            static_cast<double>(values_[gain]), static_cast<double>(values_[mix])};
}

void FilterPro::smooth() noexcept {
    if (values_[response] >= immediate) {
        return;
    }
    const double share = std::max(values_[response], 1) / static_cast<double>(immediate);
    const Glide goal = target();
    approach(now_.volume, goal.volume, share);
    approach(now_.q, goal.q, share);
    approach(now_.gain, goal.gain, share);
    approach(now_.mix, goal.mix, share);
    now_.frequency += (goal.frequency - now_.frequency) * share;
    if (std::fabs(goal.frequency - now_.frequency) < 0.001) {
        now_.frequency = goal.frequency;
    }
}

double FilterPro::cutoff() const noexcept {
    double hertz = now_.frequency;
    if (values_[lfo_amplitude] != 0) {
        // The whole swing stays within the range of the frequency.
        const double depth = values_[lfo_amplitude] / 32768.0 * (highest_frequency / 2.0);
        hertz = std::clamp(hertz, depth, highest_frequency - depth) +
                depth * lfo_.value() / FilterLfo::max_value;
    }
    // Below 44100 Hz, the top of the range must stay below half the rate, or the filters would
    // be unstable.
    hertz = std::min(hertz, highest_frequency * std::min(info_.sample_rate / 44100.0, 1.0));
    return std::max(hertz, lowest_frequency);
}

FilterPro::Coefficients FilterPro::design(double hertz) const noexcept {
    const double angle = 2.0 * std::numbers::pi * hertz / info_.sample_rate;
    const std::int32_t kind = values_[type];

    if (kind == low_pass_6db || kind == high_pass_6db) {
        const double pole = std::exp(-angle);
        if (kind == low_pass_6db) {
            return {1.0 - pole, 0.0, 0.0, -pole, 0.0};
        }
        return {pole, -pole, 0.0, -pole, 0.0};
    }

    const double ratio = now_.q / 16384.0;
    double resonance = std::max(ratio * ratio * ratio * ratio, lowest_q);
    // These types share a high resonance between their stages.
    if (resonance > 1.0 && (kind <= band_pass || kind == all_pass)) {
        resonance = std::pow(resonance, 1.0 / static_cast<double>(stages()));
    }
    const double cosine = std::cos(angle);
    const double sine = std::sin(angle);
    const double alpha = sine / (2.0 * resonance);
    // The gain runs from -24 to 24 dB.
    const double a = std::pow(10.0, (now_.gain - 16384.0) / 16384.0 * 24.0 / 40.0);

    double b0 = 0.0;
    double b1 = 0.0;
    double b2 = 0.0;
    double a0 = 1.0 + alpha;
    double a1 = -2.0 * cosine;
    double a2 = 1.0 - alpha;
    switch (kind) {
    case low_pass:
        b1 = 1.0 - cosine;
        b0 = b2 = b1 / 2.0;
        break;
    case high_pass:
        b1 = -(1.0 + cosine);
        b0 = b2 = -b1 / 2.0;
        break;
    case band_pass:
        b0 = sine / 2.0;
        b2 = -b0;
        break;
    case band_pass_peak:
        b0 = alpha;
        b2 = -alpha;
        break;
    case notch:
        b0 = b2 = 1.0;
        b1 = a1;
        break;
    case all_pass:
        b0 = a2;
        b1 = a1;
        b2 = a0;
        break;
    case peaking:
        b0 = 1.0 + alpha * a;
        b1 = a1;
        b2 = 1.0 - alpha * a;
        a0 = 1.0 + alpha / a;
        a2 = 1.0 - alpha / a;
        break;
    default: {
        // The two shelves mirror each other.
        const double side = kind == low_shelf ? 1.0 : -1.0;
        const double slope = 2.0 * std::sqrt(a) * alpha;
        const double plus = a + 1.0;
        const double minus = (a - 1.0) * side;
        b0 = a * (plus - minus * cosine + slope);
        b1 = 2.0 * a * side * ((a - 1.0) - plus * side * cosine);
        b2 = a * (plus - minus * cosine - slope);
        a0 = plus + minus * cosine + slope;
        a1 = -2.0 * side * ((a - 1.0) + plus * side * cosine);
        a2 = plus + minus * cosine - slope;
        break;
    }
    }
    return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}

/// Takes over the settings. In the modes with smoothing, the old filter fades into the new one.
void FilterPro::retune() noexcept {
    const double hertz = cutoff();
    const Coefficients next = design(hertz);
    if (next == current_.coefficients) {
        return;
    }
    if (values_[mode] >= 2 && values_[response] < immediate) {
        // The fade lasts until the next step.
        const std::int32_t rate = values_[lfo_amplitude] != 0
                                      ? FilterLfo::rate(values_[lfo_frequency_unit])
                                      : response_rate;
        previous_ = current_;
        fade_position_ = 0;
        fade_length_ = info_.sample_rate / static_cast<std::uint32_t>(rate);
    } else {
        fade_length_ = 0;
    }
    current_.coefficients = next;
    // A biquad whose frequency falls to less than half starts from silence.
    if (hertz * 2.0 < hertz_ && values_[type] < low_pass_6db) {
        current_.state = {};
    }
    hertz_ = hertz;
}

void FilterPro::clear() noexcept {
    current_.state = {};
    previous_.state = {};
    fade_length_ = 0;
}

void FilterPro::handle(const Event& event) noexcept {
    switch (event.type) {
    case EventType::controller: {
        const std::size_t count = stages();
        const std::int32_t kind = values_[type];
        const bool mono = values_[mode] % 2 != 0;
        set_controller(event.controller, event.value);
        lfo_clock_.set_rate(FilterLfo::rate(values_[lfo_frequency_unit]));
        // Another kind or number of filters starts from silence.
        if (kind != values_[type] || count != stages()) {
            clear();
        } else if (mono && values_[mode] % 2 == 0) {
            current_.state[1] = {};
            previous_.state[1] = {};
        }
        if (values_[response] >= immediate) {
            now_ = target();
        }
        if (event.controller == set_lfo_phase) {
            lfo_.restart(FilterLfo::phase(values_[set_lfo_phase], event.automation),
                         values_[lfo_waveform]);
        } else if (event.controller == lfo_waveform || event.controller == lfo_amplitude) {
            lfo_.refresh(values_[lfo_waveform]);
        }
        retune();
        break;
    }
    case EventType::note_on:
        lfo_.restart(FilterLfo::phase(values_[set_lfo_phase]), values_[lfo_waveform]);
        retune();
        break;
    case EventType::stop:
        clear();
        break;
    default:
        break;
    }
}

unsigned FilterPro::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) { render(segment, args.timing); });
    return 2;
}

double FilterPro::run(Cascade& cascade, std::size_t channel, double input,
                      std::size_t count) noexcept {
    const Coefficients& k = cascade.coefficients;
    double value = input;
    for (std::size_t i = 0; i < count; ++i) {
        Stage& stage = cascade.state[channel][i];
        const double output = without_denormals_64(
            k.b0 * value + k.b1 * stage.x1 + k.b2 * stage.x2 - k.a1 * stage.y1 - k.a2 * stage.y2);
        stage = {value, stage.x1, output, stage.y1};
        value = output;
    }
    return value;
}

void FilterPro::render(const Segment& segment, const Timing& timing) noexcept {
    const std::size_t channels = values_[mode] % 2 != 0 ? 1 : max_channels;
    const std::size_t count = stages();
    std::uint32_t done = 0;
    while (done < segment.frames) {
        const std::uint32_t frames = std::min(
            {segment.frames - done, response_clock_.frames_left(), lfo_clock_.frames_left()});
        const auto wet = static_cast<double>(now_.mix) / 32768.0;
        const auto level = static_cast<double>(now_.volume) / 32768.0;
        for (std::uint32_t i = done; i < done + frames; ++i) {
            const bool fading = fade_position_ < fade_length_;
            const double share = fading ? static_cast<double>(fade_position_) / fade_length_ : 1.0;
            for (std::size_t c = 0; c < channels; ++c) {
                const double input = segment.inputs[c][i];
                double value = run(current_, c, input, count);
                if (fading) {
                    const double old = run(previous_, c, input, count);
                    value = old + (value - old) * share;
                }
                segment.outputs[c][i] = static_cast<float>((input + (value - input) * wet) * level);
            }
            if (fading) {
                ++fade_position_;
            }
        }
        done += frames;
        bool changed = false;
        if (response_clock_.advance(frames)) {
            smooth();
            changed = true;
        }
        if (lfo_clock_.advance(frames)) {
            lfo_.step(values_[lfo_frequency_unit], values_[lfo_frequency], values_[lfo_waveform],
                      timing, info_.sample_rate);
            changed = changed || values_[lfo_amplitude] != 0;
        }
        if (changed) {
            retune();
        }
    }
    if (channels == 1) {
        std::copy_n(segment.outputs[0], segment.frames, segment.outputs[1]);
    }
}

} // namespace tracker::modules
