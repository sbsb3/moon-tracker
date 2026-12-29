#include "formats/wav_writer.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>

namespace tracker::formats {

namespace {

template <std::size_t Bytes> void put(std::ostream& stream, std::uint32_t value) {
    std::array<char, Bytes> bytes{};
    for (auto& byte : bytes) {
        byte = static_cast<char>(static_cast<unsigned char>(value & 0xFFU));
        value >>= 8U;
    }
    stream.write(bytes.data(), bytes.size());
}

} // namespace

void write_wav_header(std::ostream& stream, std::uint32_t sample_rate, std::uint64_t frames) {
    constexpr std::uint32_t channels = 2;
    constexpr std::uint32_t frame_size = channels * sizeof(float);
    constexpr std::uint32_t float_format = 3;
    const auto data_size =
        static_cast<std::uint32_t>(std::min(frames, max_wav_frames) * frame_size);
    stream.write("RIFF", 4);
    put<4>(stream, 36 + data_size);
    stream.write("WAVEfmt ", 8);
    put<4>(stream, 16);
    put<2>(stream, float_format);
    put<2>(stream, channels);
    put<4>(stream, sample_rate);
    put<4>(stream, sample_rate * frame_size);
    put<2>(stream, frame_size);
    put<2>(stream, 32);
    stream.write("data", 4);
    put<4>(stream, data_size);
}

void write_wav_samples(std::ostream& stream, std::span<const float> left,
                       std::span<const float> right) {
    for (std::size_t i = 0; i < std::min(left.size(), right.size()); ++i) {
        put<4>(stream, std::bit_cast<std::uint32_t>(left[i]));
        put<4>(stream, std::bit_cast<std::uint32_t>(right[i]));
    }
}

} // namespace tracker::formats
