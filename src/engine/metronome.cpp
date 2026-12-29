#include "engine/metronome.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace tracker::engine {

namespace {
constexpr float beat_frequency = 1000.0F;
constexpr float bar_frequency = 1600.0F;
constexpr float loudness = 0.3F;
constexpr float decay_time = 0.008F; ///< Seconds until it has fallen to 1/e.
constexpr float length = 0.06F;      ///< Seconds. It can't be heard any more by then.
} // namespace

Metronome::Metronome(std::uint32_t sample_rate) noexcept
    : sample_rate_(sample_rate),
      decay_(std::exp(-1.0F / (decay_time * static_cast<float>(sample_rate)))) {}

void Metronome::line_begins(std::int64_t line) noexcept {
    if (beat_ == 0 || line < 0 || line % beat_ != 0) {
        return;
    }
    const bool bar = bar_ != 0 && line / beat_ % bar_ == 0;
    const auto rate = static_cast<float>(sample_rate_);
    left_ = static_cast<std::uint32_t>(rate * length);
    level_ = loudness;
    phase_ = 0.0F;
    step_ = (bar ? bar_frequency : beat_frequency) / rate;
}

void Metronome::add(float* left, float* right, std::uint32_t frames) noexcept {
    const auto count = std::min(frames, left_);
    for (std::uint32_t i = 0; i < count; ++i) {
        const float sound = level_ * std::sin(phase_ * 2.0F * std::numbers::pi_v<float>);
        left[i] += sound;
        right[i] += sound;
        level_ *= decay_;
        phase_ += step_;
        phase_ -= std::floor(phase_);
    }
    left_ -= count;
}

} // namespace tracker::engine
