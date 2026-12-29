#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace tracker::formats {

struct Sound {
    std::uint32_t sample_rate = 44100;
    std::uint32_t channels = 1; ///< 1 or 2.
    /// True if 16 bits hold every value exactly.
    bool fits_16_bits = false;
    /// Interleaved; full scale is 1. Always finite.
    std::vector<float> values;

    [[nodiscard]] std::size_t frames() const noexcept { return values.size() / channels; }
};

struct SoundResult {
    std::optional<Sound> value;
    std::string error; ///< Not empty if there is no value.
};

/// Whether read_sound() knows the format. The file can still be damaged.
[[nodiscard]] bool is_known_sound(std::span<const std::byte> file);
/// Reads any sound file that we know, whatever its name: WAV, AIFF, FLAC, OGG or MP3.
[[nodiscard]] SoundResult read_sound(std::span<const std::byte> file);

/// The limits for all sound files.
inline constexpr std::uint32_t max_sound_channels = 64;
inline constexpr std::uint32_t max_sound_rate = 1'000'000;

/// How a file stores a value.
struct SoundEncoding {
    std::uint32_t bytes = 2; ///< 1 to 4, or 4 or 8 for floats.
    bool is_float = false;
    bool big_endian = false;
    bool is_unsigned = false; ///< Without effect on floats.

    bool operator==(const SoundEncoding&) const = default;
};

/// What has to be known about a file that contains nothing but values.
struct RawFormat {
    SoundEncoding encoding;
    std::uint32_t channels = 1;
    std::uint32_t sample_rate = 44100;
    std::size_t skipped_bytes = 0; ///< At the beginning.

    bool operator==(const RawFormat&) const = default;
};
/// Of more than two channels, the first two are kept.
[[nodiscard]] SoundResult read_raw_sound(std::span<const std::byte> file, const RawFormat& format);

/// Values of whole frames with this many channels, of which the first two are kept.
[[nodiscard]] std::vector<float> decode_sound(std::span<const std::byte> bytes,
                                              const SoundEncoding& encoding,
                                              std::uint32_t channels);

/// Whether these bytes are the ID of a chunk.
[[nodiscard]] bool is_chunk_id(std::span<const std::byte> bytes, std::string_view id);

} // namespace tracker::formats
