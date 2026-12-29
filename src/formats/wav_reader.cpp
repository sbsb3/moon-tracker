#include "formats/wav_reader.h"

#include "formats/byte_reader.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>

namespace tracker::formats {

namespace {

constexpr std::uint32_t integer_format = 1;
constexpr std::uint32_t float_format = 3;
constexpr std::uint32_t extensible_format = 0xFFFE;

struct Format {
    std::uint32_t kind = 0;
    std::uint32_t channels = 0;
    std::uint32_t sample_rate = 0;
    std::uint32_t bits = 0;
};

std::optional<Format> read_format(std::span<const std::byte> chunk) {
    constexpr std::size_t smallest = 16;
    if (chunk.size() < smallest) {
        return std::nullopt;
    }
    ByteReader reader(chunk);
    const auto kind = reader.read_u16();
    const auto channels = reader.read_u16();
    const auto sample_rate = reader.read_u32();
    static_cast<void>(reader.read_bytes(6)); // Follows from the rest.
    const auto bits = reader.read_u16();
    Format format{*kind, *channels, *sample_rate, *bits};
    if (format.kind == extensible_format) {
        // The size of the extension, valid bits and channel mask; then the real format.
        static_cast<void>(reader.read_bytes(8));
        const auto real = reader.read_u16();
        if (!real) {
            return std::nullopt;
        }
        format.kind = *real;
    }
    return format;
}

} // namespace

SoundResult read_wav(std::span<const std::byte> file) {
    ByteReader reader(file);
    const auto riff = reader.read_bytes(4);
    static_cast<void>(reader.read_u32()); // The size is often wrong.
    const auto wave = reader.read_bytes(4);
    if (!wave || !is_chunk_id(*riff, "RIFF") || !is_chunk_id(*wave, "WAVE")) {
        return {{}, "this isn't a WAV file"};
    }
    std::optional<Format> format;
    while (true) {
        const auto id = reader.read_bytes(4);
        const auto size = reader.read_u32();
        if (!id || !size) {
            return {{}, "the WAV file has no sound"};
        }
        const auto chunk = *reader.read_bytes(std::min<std::size_t>(*size, reader.remaining()));
        if (is_chunk_id(*id, "fmt ")) {
            format = read_format(chunk);
        } else if (is_chunk_id(*id, "data")) {
            if (!format) {
                return {{}, "the WAV file doesn't say what format it has"};
            }
            const bool is_float = format->kind == float_format;
            const bool known = is_float ? format->bits == 32 || format->bits == 64
                                        : format->kind == integer_format &&
                                              (format->bits == 8 || format->bits == 16 ||
                                               format->bits == 24 || format->bits == 32);
            if (!known || format->channels == 0 || format->channels > max_sound_channels ||
                format->sample_rate == 0 || format->sample_rate > max_sound_rate) {
                return {{}, "the WAV file has a format that isn't supported"};
            }
            Sound sound;
            sound.sample_rate = format->sample_rate;
            sound.channels = std::min(format->channels, 2U);
            sound.fits_16_bits = format->bits <= 16;
            // Only the smallest integers are unsigned.
            sound.values = decode_sound(
                chunk,
                {.bytes = format->bits / 8, .is_float = is_float, .is_unsigned = format->bits == 8},
                format->channels);
            if (sound.values.empty()) {
                return {{}, "the WAV file has no sound"};
            }
            return {std::move(sound), {}};
        }
        if (*size % 2 != 0) {
            static_cast<void>(reader.read_u8()); // Chunks are padded.
        }
    }
}

} // namespace tracker::formats
