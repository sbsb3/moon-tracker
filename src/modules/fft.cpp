// Written from the description in the SunVox manual and the output of SunVox 2.1.4d; see
// docs/fft.md.

#include "modules/fft.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace tracker::modules {

namespace {

using Complex = Fourier::Complex;

constexpr double full = 32768.0; ///< Of most controllers.
constexpr double circle = 2.0 * std::numbers::pi;
constexpr std::int32_t normal_phase_gain = 16384;
constexpr std::int32_t shift_center = 4096;

constexpr std::array<std::uint32_t, 10> own_rates{8000,  11025, 16000, 22050, 32000,
                                                  44100, 48000, 88200, 96000, 192000};

/// Written out, since the operator also looks for infinities.
[[nodiscard]] Complex turn(Complex value, Complex by) noexcept {
    return {value.real() * by.real() - value.imag() * by.imag(),
            value.real() * by.imag() + value.imag() * by.real()};
}

/// A curve through four samples, between the two in the middle.
[[nodiscard]] float between(const float* v, float t) noexcept {
    return v[1] + 0.5F * t *
                      (v[2] - v[0] +
                       t * (2.0F * v[0] - 5.0F * v[1] + 4.0F * v[2] - v[3] +
                            t * (3.0F * (v[1] - v[2]) + v[3] - v[0])));
}

template <std::size_t Size> void push(std::array<float, Size>& recent, float value) noexcept {
    std::shift_left(recent.begin(), recent.end(), 1);
    recent.back() = value;
}

} // namespace

constinit const std::array<ControllerInfo, Fft::controller_count> Fft::controller_info{{
    {"sample_rate", "Sample rate",
     "8000 Hz/11025 Hz/16000 Hz/22050 Hz/32000 Hz/44100 Hz/48000 Hz/88200 Hz/96000 Hz/192000 Hz", 0,
     9, 5, Scaling::numeric, Scope::module, 1},
    {"stereo", "Channels", "mono/stereo", 0, 1, 0, Scaling::numeric, Scope::module, 2},
    {"buffer", "Buffer (samples)", "64/128/256/512/1024/2048/4096/8192", 0, 7, 4, Scaling::numeric,
     Scope::module, 3},
    {"overlap", "Buffer overlap", "off/2x/4x", 0, 2, 1, Scaling::numeric, Scope::module, 4},
    {"feedback", "Feedback", "", 0, 32768, 0, Scaling::level, Scope::module, 5},
    {"noise_reduction", "Noise reduction", "", 0, 32768, 0, Scaling::level, Scope::module, 6},
    {"phase_gain", "Phase gain", "/ 16384", 0, 32768, 16384, Scaling::numeric, Scope::module, 7},
    {"all_pass", "All-pass filter", "", 0, 32768, 0, Scaling::level, Scope::module, 8},
    {"spread", "Frequency spread", "", 0, 32768, 0, Scaling::level, Scope::module, 9},
    {"random_phase", "Random phase", "", 0, 32768, 0, Scaling::level, Scope::module, 10},
    {"random_phase_lite", "Random phase (lite)", "", 0, 32768, 0, Scaling::level, Scope::module,
     11},
    {"shift", "Frequency shift", "", 0, 8192, 4096, Scaling::level, Scope::module, 12, false, 4096},
    {"deform1", "Deform 1", "", 0, 32768, 0, Scaling::level, Scope::module, 13},
    {"deform2", "Deform 2", "", 0, 32768, 0, Scaling::level, Scope::module, 14},
    {"high_pass", "High-pass cutoff", "", 0, 32768, 0, Scaling::level, Scope::module, 15},
    {"low_pass", "Low-pass cutoff", "", 0, 32768, 32768, Scaling::level, Scope::module, 16},
    {"volume", "Volume", "", 0, 32768, 32768, Scaling::level, Scope::module, 17},
}};

void Fft::prepare(const PrepareInfo& info) {
    sample_rate_ = info.sample_rate;
    seed_ = info.seed;
    std::size_t size = smallest_buffer;
    for (auto& tables : tables_) {
        tables.fourier.prepare(size);
        tables.window.resize(size);
        for (std::size_t i = 0; i < size; ++i) {
            tables.window[i] = 0.5 - 0.5 * std::cos(circle * static_cast<double>(i) /
                                                    static_cast<double>(size - 1));
        }
        size *= 2;
    }
    const std::size_t largest = size / 2;
    for (auto& channel : channels_) {
        channel.heard.assign(largest, 0.0);
        channel.ready.assign(largest, 0.0);
        channel.last.assign(largest, 0.0);
    }
    work_.assign(largest, {});
    copy_.assign(largest / 2 + 1, {});
    static_cast<void>(begin_again());
}

bool Fft::begin_again() noexcept {
    random_ = Random(seed_);
    reset();
    return true;
}

void Fft::reset() noexcept {
    own_rate_ = own_rates[static_cast<std::size_t>(values_[rate])];
    now_ = &tables_[static_cast<std::size_t>(values_[buffer])];
    size_ = now_->window.size();
    hop_ = size_ >> static_cast<unsigned>(values_[overlap]);
    resample_position_ = 0;
    // In SunVox, resampling begins with four silent samples.
    fill_ = own_rate_ == sample_rate_ ? 0 : history;
    turned_ = 0;
    for (auto& channel : channels_) {
        clear(channel);
    }
}

void Fft::clear(Channel& channel) noexcept {
    std::ranges::fill(channel.heard, 0.0);
    std::ranges::fill(channel.ready, 0.0);
    std::ranges::fill(channel.last, 0.0);
    channel.recent_input = {};
    channel.recent_output = {};
}

unsigned Fft::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [this](const Segment& segment) { render(segment); });
    return 2;
}

void Fft::handle(const Event& event) noexcept {
    if (event.type == EventType::stop) {
        reset();
    } else if (event.type == EventType::controller) {
        const std::int32_t before = controller(event.controller);
        set_controller(event.controller, event.value);
        if (controller(event.controller) == before) {
            return;
        }
        if (event.controller == stereo) {
            clear(channels_[1]);
        } else if (event.controller <= overlap) {
            reset();
        }
    }
}

void Fft::render(const Segment& segment) noexcept {
    const std::size_t count = channels();
    std::array<float, max_channels> frame{};
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        for (std::size_t c = 0; c < count; ++c) {
            frame[c] = segment.inputs[c][i];
        }
        if (own_rate_ == sample_rate_) {
            frame = step(frame);
        } else {
            // The output comes first, so that it always lags behind by the same time.
            std::array<float, max_channels> output{};
            const float place =
                static_cast<float>(resample_position_) / static_cast<float>(sample_rate_);
            for (std::size_t c = 0; c < count; ++c) {
                output[c] = between(channels_[c].recent_output.data(), place);
                push(channels_[c].recent_input, frame[c]);
            }
            resample_position_ += own_rate_;
            while (resample_position_ >= sample_rate_) {
                resample_position_ -= sample_rate_;
                const auto early =
                    static_cast<float>(resample_position_) / static_cast<float>(own_rate_);
                std::array<float, max_channels> taken{};
                for (std::size_t c = 0; c < count; ++c) {
                    taken[c] = between(channels_[c].recent_input.data(), 1.0F - early);
                }
                taken = step(taken);
                for (std::size_t c = 0; c < count; ++c) {
                    push(channels_[c].recent_output, taken[c]);
                }
            }
            frame = output;
        }
        for (std::size_t c = 0; c < max_channels; ++c) {
            segment.outputs[c][i] = frame[c < count ? c : 0];
        }
    }
}

std::array<float, max_channels> Fft::step(const std::array<float, max_channels>& input) noexcept {
    std::array<float, max_channels> output{};
    const std::size_t count = channels();
    for (std::size_t c = 0; c < count; ++c) {
        channels_[c].heard[size_ - hop_ + fill_] = input[c];
        output[c] = static_cast<float>(channels_[c].ready[fill_]);
    }
    if (++fill_ == hop_) {
        fill_ = 0;
        for (std::size_t c = 0; c < count; ++c) {
            transform(channels_[c]);
        }
        // The size is a power of two, so this also works for negative distances.
        turned_ = (turned_ + static_cast<std::size_t>(shift_distance()) * hop_) & (size_ - 1);
    }
    return output;
}

void Fft::transform(Channel& channel) noexcept {
    const auto size = static_cast<std::ptrdiff_t>(size_);
    const auto hop = static_cast<std::ptrdiff_t>(hop_);
    const std::vector<double>& window = now_->window;
    const bool windowed = values_[overlap] == 2;
    const double returned = values_[feedback] / full;
    for (std::size_t i = 0; i < size_; ++i) {
        work_[i] = channel.heard[i] * (windowed ? window[i] : 1.0) + channel.last[i] * returned;
    }
    const auto frame = std::span(work_).first(size_);
    now_->fourier.forward(frame);
    change_spectrum();
    for (std::size_t i = 1; i < size_ / 2; ++i) {
        work_[size_ - i] = std::conj(work_[i]);
    }
    now_->fourier.backward(frame);

    std::shift_left(channel.heard.begin(), channel.heard.begin() + size, hop);
    std::shift_left(channel.ready.begin(), channel.ready.begin() + size, hop);
    std::fill(channel.ready.begin() + size - hop, channel.ready.begin() + size, 0.0);
    const double gain = values_[volume] / full / static_cast<double>(size_);
    for (std::size_t i = 0; i < size_; ++i) {
        const double value = work_[i].real() * gain;
        // Without feedback there is nothing to keep. The other limit avoids denormal numbers.
        channel.last[i] = returned == 0.0 || std::fabs(value) < 1.0e-15 ? 0.0 : value;
        // With both windows, the frames add up to 1.5.
        channel.ready[i] += value * (values_[overlap] == 0 ? 1.0
                                     : windowed            ? window[i] * (2.0 / 3.0)
                                                           : window[i]);
    }
}

void Fft::change_spectrum() noexcept {
    const auto bins = std::span(work_).first(size_ / 2 + 1);
    if (values_[noise_reduction] > 0) {
        const double limit = values_[noise_reduction] / full * static_cast<double>(size_ / 2);
        for (Complex& bin : bins) {
            if (std::norm(bin) < limit * limit) {
                bin = 0.0;
            }
        }
    }
    spread_bins(bins);
    turn_phases(bins);
    shift_bins(bins);
    deform(bins);
    filter(bins);
}

void Fft::spread_bins(std::span<Complex> bins) noexcept {
    const double farthest = values_[spread] / full * static_cast<double>(size_) / 16.0;
    if (farthest <= 1.0) {
        return;
    }
    std::ranges::copy(bins, copy_.begin());
    const auto last = static_cast<std::int32_t>(bins.size()) - 2;
    for (std::int32_t i = 1; i <= last; ++i) {
        const double drawn = random_.below(1U << 31U) / static_cast<double>(1U << 30U) - 1.0;
        const std::int32_t from = i + static_cast<std::int32_t>(drawn * farthest);
        bins[static_cast<std::size_t>(i)] =
            copy_[static_cast<std::size_t>(std::clamp(from, 1, last))];
    }
}

void Fft::turn_phases(std::span<Complex> bins) noexcept {
    const auto inner = bins.subspan(1, bins.size() - 2);
    if (values_[phase_gain] != normal_phase_gain) {
        const double gain = static_cast<double>(values_[phase_gain]) / normal_phase_gain;
        for (Complex& bin : inner) {
            bin = std::polar(std::abs(bin), std::arg(bin) * gain);
        }
    }
    const auto draw = [this] { return random_.below(1U << 31U) / static_cast<double>(1U << 31U); };
    double same = values_[all_pass] / full;
    if (values_[random_phase_lite] > 0) {
        same += draw() * values_[random_phase_lite] / full;
    }
    if (values_[random_phase] > 0) {
        const double most = values_[random_phase] / full;
        for (Complex& bin : inner) {
            bin = turn(bin, std::polar(1.0, circle * (same + (draw() - 0.5) * most)));
        }
    } else if (same > 0.0) {
        const Complex by = std::polar(1.0, circle * same);
        for (Complex& bin : inner) {
            bin = turn(bin, by);
        }
    }
}

std::int32_t Fft::shift_distance() const noexcept {
    return (values_[shift] - shift_center) * static_cast<std::int32_t>(size_ / 2) / shift_center;
}

void Fft::shift_bins(std::span<Complex> bins) noexcept {
    const std::int32_t distance = shift_distance();
    if (distance == 0) {
        return;
    }
    const std::size_t top = bins.size() - 1;
    const auto way = static_cast<std::size_t>(std::abs(distance));
    // The frequencies in between move on from frame to frame, or the frames wouldn't fit.
    const Complex by =
        std::polar(1.0, circle * static_cast<double>(turned_) / static_cast<double>(size_));
    if (distance > 0) {
        for (std::size_t i = top; i > way; --i) {
            bins[i] = turn(bins[i - way], by);
        }
        std::ranges::fill(bins.subspan(1, way), Complex{});
        bins[top] = way < top ? bins[top].real() : 0.0;
        bins[0] *= 0.5;
    } else {
        bins[top] *= 0.5;
        for (std::size_t i = 1; i + way <= top; ++i) {
            bins[i] = turn(bins[i + way], by);
        }
        std::ranges::fill(bins.last(way), Complex{});
    }
}

void Fft::deform(std::span<Complex> bins) noexcept {
    if (values_[deform1] > 0) {
        const double gain = values_[deform1] / full;
        for (std::size_t i = 1; i + 1 < bins.size(); ++i) {
            bins[i] =
                std::polar(std::abs(bins[i]), std::arg(bins[i]) * gain * static_cast<double>(i));
        }
    }
    if (values_[deform2] > 0) {
        // Limits the levels, and makes up for a part of what they lose.
        const double root = 1.0 - 0.9 * values_[deform2] / full;
        const double limit = root * root * root * root;
        const double gain = std::sqrt(root) / limit;
        const double loudest = limit * static_cast<double>(bins.size() - 1);
        for (Complex& bin : bins.subspan(1)) {
            const double level = std::abs(bin);
            bin *= level > loudest ? gain * loudest / level : gain;
        }
    }
}

void Fft::filter(std::span<Complex> bins) noexcept {
    const std::size_t top = bins.size() - 1;
    if (values_[high_pass] == 0 && values_[low_pass] == controller_info[low_pass].max) {
        return;
    }
    const auto place = [&](Controller which) {
        return static_cast<std::size_t>(values_[which]) * top / static_cast<std::size_t>(full);
    };
    const std::size_t low = place(high_pass);
    const std::size_t high = place(low_pass);
    if (high < low) { // What is between them goes.
        std::ranges::fill(bins.subspan(high, low - high + 1), Complex{});
        return;
    }
    std::ranges::fill(bins.subspan(high), Complex{});
    if (low > 0) {
        std::ranges::fill(bins.first(low + 1), Complex{});
    }
}

} // namespace tracker::modules
