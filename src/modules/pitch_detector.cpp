// Written from the description in the SunVox manual and the notes that SunVox 2.1.4d sends; see
// docs/pitch-detector.md.
//
// The autocorrelation is the method of Alain de Cheveigné and Hideki Kawahara, "YIN, a fundamental
// frequency estimator for speech and music", J. Acoust. Soc. Am. 111 (4), 2002. The low-pass
// filter is the state variable filter from Hal Chamberlin, "Musical Applications of
// Microprocessors", 2nd edition, Hayden 1985.

#include "modules/pitch_detector.h"

#include "modules/dsp.h"
#include "modules/event_tools.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace tracker::modules {

namespace {

constexpr double lowest_frequency = 16.3339;   ///< Of note 0.
constexpr std::uint32_t lowest_crossings = 25; ///< Hz, of the zero crossings.
constexpr std::uint32_t least_hop = 8;
constexpr std::uint32_t most_overlap = 32; ///< Analyses that share a sample. Limits the work.

constexpr std::array<std::uint32_t, 3> analysis_rates{12000, 24000, 44100};
constexpr std::array<std::uint32_t, 3> highest_frequencies{1000, 1000, 2000}; ///< Of the cepstrum.

/// Where the top of a peak is, from its highest point and the ones beside it.
[[nodiscard]] double top_of_peak(double before, double peak, double after) noexcept {
    const double bend = before - 2.0 * peak + after;
    return bend == 0.0 ? 0.0 : std::clamp((before - after) / (2.0 * bend), -0.5, 0.5);
}

} // namespace

constinit const std::array<ControllerInfo, PitchDetector::controller_count>
    PitchDetector::controller_info{{
        {"algorithm", "Algorithm", "zero crossing/autocorrelation/cepstrum/spectrum", 0, 3, 1,
         Scaling::numeric, Scope::module, 1},
        {"threshold", "Threshold", "", 0, 10000, 80, Scaling::level, Scope::module, 2},
        {"gain", "Gain", "", 0, 256, 0, Scaling::level, Scope::module, 3},
        {"microtones", "Microtones", "off/on", 0, 1, 1, Scaling::numeric, Scope::module, 4},
        {"finetune", "Detector finetune", "/ 256 semitone", 0, 512, 256, Scaling::level,
         Scope::module, 5, false, 256},
        {"filter_frequency", "Low-pass filter", "Hz, 0 is off", 0, 4000, 1000, Scaling::level,
         Scope::module, 6},
        {"filter_rolloff", "Low-pass roll-off", "12 dB/24 dB/36 dB/48 dB", 0, 3, 0,
         Scaling::numeric, Scope::module, 7},
        {"analysis_rate", "Analysis rate", "12000 Hz/24000 Hz/44100 Hz", 0, 2, 0, Scaling::numeric,
         Scope::module, 8},
        {"buffer", "Analysis buffer", "5 ms/11 ms/21 ms/43 ms/85 ms", 0, 4, 2, Scaling::numeric,
         Scope::module, 9},
        {"overlap", "Buffer overlap", "%", 0, 100, 50, Scaling::level, Scope::module, 10},
        {"sensitivity", "Autocorrelation threshold", "%", 0, 100, 10, Scaling::level, Scope::module,
         11},
        {"record", "Record notes", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 12},
    }};

void PitchDetector::prepare(const PrepareInfo& info) {
    sample_rate_ = info.sample_rate;
    std::size_t size = smallest_buffer;
    for (auto& tables : tables_) {
        tables.fourier.prepare(size);
        tables.hann.resize(size);
        tables.gauss.resize(size);
        const auto length = static_cast<double>(size);
        for (std::size_t i = 0; i < size; ++i) {
            const auto place = static_cast<double>(i);
            tables.hann[i] = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * place / length);
            const double distance = (place - (length - 1.0) / 2.0) / (length / 8.0);
            tables.gauss[i] = std::exp(-0.5 * distance * distance);
        }
        size *= 2;
    }
    const std::size_t largest = size / 2;
    heard_.assign(largest, 0.0F);
    samples_.assign(largest, 0.0);
    curve_.assign(largest, 0.0);
    work_.assign(largest, {});
    note_ = 0;
    reset();
}

void PitchDetector::reset() noexcept {
    filters_ = {};
    last_input_ = 0.0F;
    peak_ = 0.0F;
    since_crossing_ = sample_rate_ / lowest_crossings + 1;
    crossing_fraction_ = 0.0;
    set_filter();
    set_analysis();
}

void PitchDetector::set_filter() noexcept {
    // Beyond 1 it would be unstable. That takes a high frequency at a low sample rate.
    filter_speed_ = static_cast<float>(std::min(
        2.0 * std::sin(std::numbers::pi * values_[filter_frequency] / sample_rate_), 0.99));
}

void PitchDetector::set_analysis() noexcept {
    const auto rate = static_cast<std::size_t>(values_[analysis_rate]);
    analysis_hertz_ = analysis_rates[rate];
    size_index_ = rate + static_cast<std::size_t>(values_[buffer]);
    size_ = static_cast<std::uint32_t>(tables_[size_index_].fourier.size());
    set_hop();
    since_analysis_ = 0;
    resample_position_ = 0;
    recent_ = {};
    write_ = 0;
    std::ranges::fill(heard_, 0.0F);
}

void PitchDetector::set_hop() noexcept {
    const auto fresh = static_cast<std::uint32_t>(100 - values_[overlap]);
    hop_ = std::max({size_ * fresh / 100, size_ / most_overlap, least_hop});
}

unsigned PitchDetector::process(const ProcessArgs& args) noexcept {
    if (args.event_output == nullptr) {
        return 0;
    }
    EventOutput& output = *args.event_output;
    for_each_segment(
        args, [&](const Event& event) { handle(event, output); },
        [&](const Segment& segment) {
            for (std::uint32_t i = 0; i < segment.frames; ++i) {
                const float input = filter(segment.inputs[0][i]);
                if (values_[algorithm] == zero_crossing) {
                    count_crossings(input, segment.offset + i, output);
                } else {
                    collect(input, segment.offset + i, output);
                }
            }
        });
    return 0;
}

void PitchDetector::handle(const Event& event, EventOutput& output) noexcept {
    switch (event.type) {
    case EventType::controller: {
        const std::int32_t before = controller(event.controller);
        set_controller(event.controller, event.value);
        if (controller(event.controller) == before) {
            break;
        }
        if (event.controller == algorithm) {
            release(event.offset, output);
            reset();
        } else if (event.controller == analysis_rate || event.controller == buffer) {
            set_analysis();
        } else if (event.controller == filter_frequency) {
            set_filter();
        } else if (event.controller == overlap) {
            set_hop();
        }
        break;
    }
    case EventType::all_notes_off:
        release(event.offset, output);
        break;
    case EventType::stop:
        release(event.offset, output);
        reset();
        break;
    default:
        break;
    }
}

float PitchDetector::filter(float input) noexcept {
    if (values_[filter_frequency] == 0) {
        return input;
    }
    for (auto& state :
         std::span(filters_).first(static_cast<std::size_t>(values_[filter_rolloff]) + 1)) {
        constexpr float damping = 1.5F;
        state.low = without_denormals(state.low + filter_speed_ * state.band);
        state.band = without_denormals(state.band +
                                       filter_speed_ * (input - state.low - damping * state.band));
        input = state.low;
    }
    return input;
}

void PitchDetector::count_crossings(float input, std::uint32_t offset,
                                    EventOutput& output) noexcept {
    const std::uint32_t longest = sample_rate_ / lowest_crossings;
    since_crossing_ = std::min(since_crossing_ + 1, longest + 1);
    if (last_input_ < 0.0F && input >= 0.0F) {
        const double fraction = static_cast<double>(input) /
                                (static_cast<double>(input) - static_cast<double>(last_input_));
        if (since_crossing_ <= longest) {
            const double period = since_crossing_ + crossing_fraction_ - fraction;
            if (peak_ > 0.0F && peak_ * 10000.0F >= static_cast<float>(values_[threshold])) {
                play(sample_rate_ / std::max(period, 1.0), peak_, offset, output);
            } else {
                release(offset, output);
            }
        }
        crossing_fraction_ = fraction;
        since_crossing_ = 0;
        peak_ = 0.0F;
    } else if (since_crossing_ == longest) {
        release(offset, output);
    }
    peak_ = std::max(peak_, std::fabs(input));
    last_input_ = input;
}

void PitchDetector::collect(float input, std::uint32_t offset, EventOutput& output) noexcept {
    if (analysis_hertz_ == sample_rate_) {
        store(input, offset, output);
        return;
    }
    std::shift_left(recent_.begin(), recent_.end(), 1);
    recent_.back() = input;
    resample_position_ += analysis_hertz_;
    while (resample_position_ >= sample_rate_) {
        resample_position_ -= sample_rate_;
        // A curve through four frames, between the two in the middle.
        const float t =
            1.0F - static_cast<float>(resample_position_) / static_cast<float>(analysis_hertz_);
        const auto [a, b, c, d] = recent_;
        store(b + 0.5F * t *
                      (c - a +
                       t * (2.0F * a - 5.0F * b + 4.0F * c - d + t * (3.0F * (b - c) + d - a))),
              offset, output);
    }
}

void PitchDetector::store(float value, std::uint32_t offset, EventOutput& output) noexcept {
    heard_[write_] = value;
    write_ = write_ + 1 == size_ ? 0 : write_ + 1;
    if (++since_analysis_ >= hop_) {
        since_analysis_ = 0;
        analyse(offset, output);
    }
}

void PitchDetector::analyse(std::uint32_t offset, EventOutput& output) noexcept {
    double energy = 0.0;
    for (std::uint32_t i = 0; i < size_; ++i) {
        const double value = heard_[(write_ + i) & (size_ - 1)];
        samples_[i] = value;
        energy += value * value;
    }
    const double level = std::sqrt(energy / size_);
    // Also false for what isn't a number.
    if (!(level > 0.0 && level * 10000.0 >= values_[threshold])) {
        release(offset, output);
        return;
    }
    const double hertz = values_[algorithm] == autocorrelation ? find_by_autocorrelation()
                         : values_[algorithm] == cepstrum      ? find_by_cepstrum()
                                                               : find_by_spectrum();
    play(hertz, level, offset, output);
}

double PitchDetector::find_by_autocorrelation() noexcept {
    // How much one half of the buffer differs from what comes `lag` samples later, for every lag:
    // the energy of both pieces less twice their product. The transforms give all the products.
    const std::size_t half = size_ / 2;
    const Fourier& fourier = tables_[size_index_].fourier;
    for (std::size_t i = 0; i < size_; ++i) {
        work_[i] = {i < half ? samples_[i] : 0.0, samples_[i]};
    }
    fourier.forward(work_);
    const auto multiply = [](Fourier::Complex one, Fourier::Complex mirrored) {
        // The transforms of the real and the imaginary part, which are both real signals.
        const double a_real = one.real() + mirrored.real();
        const double a_imaginary = one.imag() - mirrored.imag();
        const double b_real = one.imag() + mirrored.imag();
        const double b_imaginary = mirrored.real() - one.real();
        return Fourier::Complex{(a_real * b_real + a_imaginary * b_imaginary) / 4.0,
                                (a_real * b_imaginary - a_imaginary * b_real) / 4.0};
    };
    for (std::size_t i = 0; i <= half; ++i) {
        const std::size_t mirror = (size_ - i) & (size_ - 1);
        const auto product = multiply(work_[i], work_[mirror]);
        work_[mirror] = std::conj(product);
        work_[i] = product;
    }
    fourier.backward(work_);

    double fixed = 0.0;
    for (std::size_t i = 0; i < half; ++i) {
        fixed += samples_[i] * samples_[i];
    }
    double moving = fixed;
    double sum = 0.0;
    double total = fixed;
    for (std::size_t i = half; i < size_; ++i) {
        total += samples_[i] * samples_[i];
    }
    curve_[0] = 1.0;
    for (std::size_t lag = 1; lag < half; ++lag) {
        moving += samples_[lag + half - 1] * samples_[lag + half - 1] -
                  samples_[lag - 1] * samples_[lag - 1];
        double difference = fixed + moving - 2.0 * work_[lag].real() / size_;
        if (difference < total * 1.0e-12) {
            difference = 0.0; // Only rounding is left.
        }
        sum += difference;
        // In relation to the average of the shorter lags.
        curve_[lag] = sum > 0.0 ? difference * static_cast<double>(lag) / sum : 1.0;
    }
    const double limit = values_[sensitivity] / 100.0;
    for (std::size_t lag = 2; lag < half; ++lag) {
        if (curve_[lag] < limit) {
            while (lag + 1 < half && curve_[lag + 1] < curve_[lag]) {
                ++lag;
            }
            const double after = curve_[lag + 1 < half ? lag + 1 : lag];
            return analysis_hertz_ /
                   (static_cast<double>(lag) + top_of_peak(curve_[lag - 1], curve_[lag], after));
        }
    }
    return 0.0;
}

void PitchDetector::transform(const std::vector<double>& window) noexcept {
    for (std::size_t i = 0; i < size_; ++i) {
        work_[i] = samples_[i] * window[i];
    }
    tables_[size_index_].fourier.forward(work_);
}

std::size_t PitchDetector::shortest_period() const noexcept {
    return analysis_hertz_ / highest_frequencies[static_cast<std::size_t>(values_[analysis_rate])];
}

double PitchDetector::find_by_cepstrum() noexcept {
    // The spectrum of the spectrum: harmonics at equal distances make a peak at their period.
    constexpr double floor = 0.1;
    transform(tables_[size_index_].hann);
    for (std::size_t i = 0; i < size_; ++i) {
        work_[i] = std::log(std::norm(work_[i]) + floor);
    }
    tables_[size_index_].fourier.backward(work_);
    const std::size_t first = shortest_period();
    std::size_t best = first;
    for (std::size_t i = first; i < size_ / 2; ++i) {
        if (work_[i].real() > work_[best].real()) {
            best = i;
        }
    }
    const double before = work_[best - 1].real();
    const double peak = work_[best].real();
    if (before > peak) {
        return 0.0; // The slope of the spectrum itself.
    }
    return analysis_hertz_ /
           (static_cast<double>(best) + top_of_peak(before, peak, work_[best + 1].real()));
}

double PitchDetector::find_by_spectrum() noexcept {
    // With this window, the logarithm of a peak is a parabola.
    constexpr double floor = 1.0e-30;
    transform(tables_[size_index_].gauss);
    const auto power = [this](std::size_t i) { return std::norm(work_[i]); };
    std::size_t best = 1;
    for (std::size_t i = 2; i < size_ / 2; ++i) {
        if (power(i) > power(best)) {
            best = i;
        }
    }
    const auto height = [&](std::size_t i) { return std::log(power(i) + floor); };
    return analysis_hertz_ *
           (static_cast<double>(best) +
            top_of_peak(height(best - 1), height(best), height(best + 1))) /
           size_;
}

void PitchDetector::play(double hertz, double level, std::uint32_t offset,
                         EventOutput& output) noexcept {
    std::int32_t pitch = sent_pitch_;
    if (hertz > 0.0) {
        const double exact = std::log2(hertz / lowest_frequency) * octave +
                             (controller_info[finetune].zero - values_[finetune]);
        // Beyond every note, but far from the limits of the type.
        pitch = static_cast<std::int32_t>(std::lround(std::clamp(exact, -1.0e5, 1.0e5)));
        if (values_[microtones] == 0) {
            pitch = key_of(pitch) * semitone;
        }
    } else if (note_ == 0) {
        return; // Without a pitch, a note that sounds goes on, but none begins.
    }
    const auto velocity = static_cast<std::int32_t>(
        std::min(level * max_velocity * (1 + values_[gain]), static_cast<double>(max_velocity)));
    if (note_ == 0) {
        note_ = ++last_note_;
        output.send(EventOutput::all_ports,
                    note_on_event(note_, pitch, velocity, live_lane, offset));
    } else {
        if (pitch != sent_pitch_) {
            output.send(EventOutput::all_ports, pitch_event(note_, pitch, offset));
        }
        if (velocity != sent_velocity_) {
            output.send(EventOutput::all_ports, velocity_event(note_, velocity, offset));
        }
    }
    sent_pitch_ = pitch;
    sent_velocity_ = velocity;
}

void PitchDetector::release(std::uint32_t offset, EventOutput& output) noexcept {
    if (note_ != 0) {
        output.send(EventOutput::all_ports, note_off_event(note_, offset));
        note_ = 0;
    }
}

} // namespace tracker::modules
