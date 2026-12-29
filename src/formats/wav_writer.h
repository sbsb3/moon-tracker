#pragma once

#include <cstdint>
#include <ostream>
#include <span>

namespace tracker::formats {

/// The most stereo frames that fit in a WAV file, whose sizes have 32 bits.
inline constexpr std::uint64_t max_wav_frames = (0xFFFFFFFFULL - 36) / 8;

/// Writes the header of a 32-bit float stereo file. `frames` must match the samples that follow
/// and be at most max_wav_frames.
void write_wav_header(std::ostream& stream, std::uint32_t sample_rate, std::uint64_t frames);

/// Appends samples. Both channels must have the same size.
void write_wav_samples(std::ostream& stream, std::span<const float> left,
                       std::span<const float> right);

} // namespace tracker::formats
