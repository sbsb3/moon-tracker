// Written from the user manual and the output of SunVox 2.1.4d; see docs/adsr.md.

#include "modules/envelope.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace tracker::modules {

namespace {

constexpr std::int32_t one = envelope_one;
constexpr std::uint32_t phase_bits = 15;
constexpr std::uint32_t phase_end = 1U << 30U; ///< The end of a stage.
constexpr float smoothing_hertz = 100.0F;

enum Curve : std::uint8_t {
    linear,
    square,
    fourth_power,
    square_mirrored,
    fourth_power_mirrored,
    cosine,
    at_once,
    nearly_at_once,
    two_steps,
    four_steps,
    eight_steps,
    sixteen_steps
};

constexpr std::int32_t squared(std::int32_t x) noexcept {
    return static_cast<std::int32_t>(std::int64_t{x} * x >> phase_bits);
}

/// Where a curve has a height, rounded down.
std::int32_t place_on_curve(std::int32_t type, std::int32_t height) noexcept {
    const auto root = [](double x) { return std::sqrt(x * one); };
    switch (type) {
    case square:
        return static_cast<std::int32_t>(root(height));
    case fourth_power:
        return static_cast<std::int32_t>(root(root(height)));
    case square_mirrored:
        return static_cast<std::int32_t>(one - root(one - height));
    case fourth_power_mirrored:
        return static_cast<std::int32_t>(one - root(root(one - height)));
    case cosine:
        return static_cast<std::int32_t>(std::acos(1.0 - 2.0 * height / one) / std::numbers::pi *
                                         one);
    case at_once:
        return 1;
    case nearly_at_once:
        return height / 32;
    default:
        return envelope_curve(type, height);
    }
}

} // namespace

std::int32_t envelope_curve(std::int32_t type, std::int32_t x) noexcept {
    switch (type) {
    case square:
        return squared(x);
    case fourth_power:
        return squared(squared(x));
    case square_mirrored:
        return one - squared(one - x);
    case fourth_power_mirrored:
        return one - squared(squared(one - x));
    case cosine: {
        constexpr float pi = std::numbers::pi_v<float>;
        const float angle = static_cast<float>(x) / static_cast<float>(one) * pi - pi / 2.0F;
        return static_cast<std::int32_t>((std::sin(angle) + 1.0F) * 16384.0F);
    }
    case at_once:
        return x > 0 ? one : 0;
    case nearly_at_once:
        return std::min(x * 32, one);
    case two_steps:
        return x & ~(one / 2 - 1);
    case four_steps:
        return x & ~(one / 4 - 1);
    case eight_steps:
        return x & ~(one / 8 - 1);
    case sixteen_steps:
        return x & ~(one / 16 - 1);
    default:
        return x;
    }
}

std::uint32_t envelope_phase_step(std::uint32_t sample_rate, std::int32_t milliseconds) noexcept {
    const std::uint64_t frames =
        std::uint64_t{sample_rate} * static_cast<std::uint32_t>(milliseconds) / 1000;
    return frames == 0 ? phase_end - 1 : static_cast<std::uint32_t>(phase_end / frames);
}

void Envelope::start(const EnvelopeSettings& settings, EnvelopeSettings::Restart restart) noexcept {
    const std::int32_t height = active() ? std::min(static_cast<std::int32_t>(level_), one - 1) : 0;
    rewind(settings);
    if (height > 0 && stage_ == Stage::attack) {
        if (restart == EnvelopeSettings::soft) {
            rest_ = std::int64_t{height} << phase_bits;
        } else if (restart == EnvelopeSettings::softer) {
            const auto place = place_on_curve(settings.attack_curve, height);
            phase_ = static_cast<std::uint32_t>(std::clamp(place, 0, one - 1)) << phase_bits;
        }
    }
}

void Envelope::rewind(const EnvelopeSettings& settings) noexcept {
    stage_ = settings.attack_step >= phase_end - 1 ? Stage::decay : Stage::attack;
    phase_ = 0;
    releasing_ = false;
    release_phase_ = 0;
    rest_ = 0;
}

void Envelope::begin_release() noexcept {
    if (active() && !releasing_) {
        releasing_ = true;
        release_phase_ = 0;
    }
}

float Envelope::next(const EnvelopeSettings& settings, bool stopped, bool& repeated) noexcept {
    if (!active()) {
        return 0.0F;
    }
    if (releasing_) {
        release_phase_ += settings.release_step;
        if (release_phase_ >= phase_end) {
            if (settings.sustain != EnvelopeSettings::repeat || stopped) {
                stage_ = Stage::idle;
                return level_ = 0.0F;
            }
            rewind(settings);
            repeated = true;
        }
    }
    const std::int32_t lowest = settings.sustain_level;
    std::int32_t height = lowest;
    if (stage_ == Stage::attack) {
        phase_ += settings.attack_step;
        height = one;
        if (phase_ < phase_end) {
            height = envelope_curve(settings.attack_curve,
                                    static_cast<std::int32_t>(phase_ >> phase_bits));
        } else {
            stage_ = Stage::decay;
            phase_ = 0;
        }
    } else if (stage_ == Stage::decay) {
        phase_ += settings.decay_step;
        if (phase_ < phase_end) {
            const std::int32_t above =
                envelope_curve(settings.decay_curve,
                               static_cast<std::int32_t>((phase_end - phase_) >> phase_bits));
            height += static_cast<std::int32_t>(std::int64_t{one - lowest} * above >> phase_bits);
        } else {
            stage_ = Stage::sustain;
        }
    }
    std::int32_t rest = 0;
    if (rest_ > 0) {
        rest_ -= std::int64_t{settings.attack_step} * 2;
        rest = static_cast<std::int32_t>(std::max<std::int64_t>(rest_, 0) >> phase_bits);
    }
    if (!releasing_) {
        if (stage_ == Stage::sustain && settings.sustain != EnvelopeSettings::hold) {
            begin_release(); // From the next frame on.
        }
        return level_ = static_cast<float>(height + rest);
    }
    const std::int32_t left =
        envelope_curve(settings.release_curve,
                       static_cast<std::int32_t>((phase_end - release_phase_) >> phase_bits));
    return level_ =
               static_cast<float>(height) * (static_cast<float>(left) / static_cast<float>(one)) +
               static_cast<float>(rest);
}

float smoothing_share(std::uint32_t sample_rate) noexcept {
    return static_cast<float>(1.0 -
                              std::exp(-2.0 * std::numbers::pi * smoothing_hertz / sample_rate));
}

void SmoothVolume::set(std::int32_t volume) noexcept {
    first_ = second_ = static_cast<float>(volume) / static_cast<float>(one);
}

float SmoothVolume::next(std::int32_t volume, float share) noexcept {
    const float target = static_cast<float>(volume) / static_cast<float>(one);
    constexpr float near = 1.0F / static_cast<float>(one);
    if (std::fabs(target - first_) <= near && std::fabs(target - second_) <= near) {
        set(volume);
    } else {
        first_ += (target - first_) * share;
        second_ += (first_ - second_) * share;
    }
    return second_;
}

} // namespace tracker::modules
