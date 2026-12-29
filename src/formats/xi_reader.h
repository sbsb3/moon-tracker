#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace tracker::formats {

/// Numbers as they are in the file, unless something else is said. They aren't checked.
struct XiEnvelope {
    struct Point {
        std::uint16_t tick = 0;
        std::uint16_t level = 0; ///< Up to 64.
    };
    std::vector<Point> points; ///< At most 12.
    std::uint8_t sustain = 0;  ///< Numbers of points.
    std::uint8_t loop_start = 0;
    std::uint8_t loop_end = 0;
    bool on = false;
    bool sustained = false;
    bool looped = false;
};

struct XiSample {
    std::string name;
    std::uint32_t loop_start = 0; ///< In frames, like the next one.
    std::uint32_t loop_length = 0;
    bool looped = false;
    bool ping_pong = false; ///< Only if it is looped.
    std::uint8_t volume = 64;
    std::int8_t finetune = 0; ///< 128 would be a semitone.
    std::uint8_t panning = 128;
    std::int8_t relative_note = 0;
    std::uint32_t bits = 16; ///< 8 or 16, or 32 for floats.
    std::uint32_t channels = 1;
    std::vector<float> values; ///< Interleaved; full scale is 1. Empty if there is no sound.
};

struct XiInstrument {
    std::string name;
    std::array<std::uint8_t, 96> sample_of_note{};
    XiEnvelope volume_envelope;
    XiEnvelope panning_envelope;
    /// Sine, ramp, square, or none, as SunVox numbers them.
    std::uint8_t vibrato_type = 0;
    std::uint8_t vibrato_sweep = 0;
    std::uint8_t vibrato_depth = 0;
    std::uint8_t vibrato_rate = 0;
    std::uint16_t fadeout = 0;
    std::uint8_t volume = 64;
    std::int8_t finetune = 0;
    std::int8_t relative_note = 0;
    std::vector<XiSample> samples;
};

struct XiResult {
    std::optional<XiInstrument> value;
    std::string error; ///< Not empty if there is no value.
};

inline constexpr std::size_t max_xi_samples = 128;

[[nodiscard]] bool is_xi(std::span<const std::byte> file);

/// Reads an instrument of FastTracker 2, also with the additions of SunVox. A file that ends early
/// gives what is there.
[[nodiscard]] XiResult read_xi(std::span<const std::byte> file);

} // namespace tracker::formats
