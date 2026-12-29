#pragma once

#include <cstdint>

namespace tracker::engine {

/// Clicks on the beats of a song. For the audio thread.
class Metronome {
public:
    explicit Metronome(std::uint32_t sample_rate) noexcept;

    /// A click every `beat` lines, and a higher one every `bar` beats. 0 turns either off.
    void set(std::uint32_t beat, std::uint32_t bar) noexcept {
        beat_ = beat;
        bar_ = bar;
    }
    /// Call it when a line begins.
    void line_begins(std::int64_t line) noexcept;
    /// Adds the sound of a click that has begun.
    void add(float* left, float* right, std::uint32_t frames) noexcept;

private:
    std::uint32_t sample_rate_;
    std::uint32_t beat_ = 0;
    std::uint32_t bar_ = 0;
    std::uint32_t left_ = 0; ///< Frames until the click ends.
    float decay_;            ///< Per frame.
    float level_ = 0.0F;
    float phase_ = 0.0F; ///< From 0 to 1.
    float step_ = 0.0F;
};

} // namespace tracker::engine
