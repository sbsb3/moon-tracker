#include "formats/aiff_reader.h"

#include "formats/byte_reader.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

namespace tracker::formats {

namespace {

// Unlike all our other formats, this one begins numbers with their highest byte.
std::uint64_t number(std::span<const std::byte> bytes) {
    std::uint64_t value = 0;
    for (const auto byte : bytes) {
        value = value << 8 | std::to_integer<std::uint64_t>(byte);
    }
    return value;
}

/// A float of 80 bits, rounded. 0 if it's no possible sample rate.
std::uint32_t read_rate(std::span<const std::byte> bytes) {
    const auto exponent = static_cast<int>(number(bytes.first(2))); // With the sign on top.
    // The point is behind the first of the 64 bits, and the exponent is stored plus 16383.
    const double rate =
        std::ldexp(static_cast<double>(number(bytes.subspan(2, 8))), exponent - 16383 - 63);
    return rate >= 1.0 && rate <= double{max_sound_rate}
               ? static_cast<std::uint32_t>(std::lround(rate))
               : 0;
}

struct Format {
    std::uint32_t channels = 0;
    std::uint64_t frames = 0;
    std::uint32_t bits = 0;
    std::uint32_t sample_rate = 0;
    SoundEncoding encoding;
};

/// Nothing if the chunk is too short or its sound can't be read.
std::optional<Format> read_format(std::span<const std::byte> chunk, bool has_compression) {
    constexpr std::size_t plain_size = 18;
    if (chunk.size() < plain_size + (has_compression ? 4 : 0)) {
        return std::nullopt;
    }
    Format format;
    format.channels = static_cast<std::uint32_t>(number(chunk.first(2)));
    format.frames = number(chunk.subspan(2, 4));
    format.bits = static_cast<std::uint32_t>(number(chunk.subspan(6, 2)));
    format.sample_rate = read_rate(chunk.subspan(8, 10));
    format.encoding.big_endian = true;
    if (has_compression) {
        const auto type = chunk.subspan(plain_size, 4);
        const auto is = [&](std::string_view id) { return is_chunk_id(type, id); };
        if (is("fl32") || is("FL32") || is("fl64") || is("FL64")) {
            format.encoding.is_float = true;
            format.bits = is("fl32") || is("FL32") ? 32 : 64; // Some files say 16 here.
        } else if (is("sowt")) {
            format.encoding.big_endian = false;
        } else if (is("raw ")) {
            format.encoding.is_unsigned = true;
        } else if (!is("NONE") && !is("twos")) {
            return std::nullopt;
        }
    }
    // Values with other numbers of bits fill whole bytes from the top.
    format.encoding.bytes = (format.bits + 7) / 8;
    const bool known = format.bits > 0 && (format.encoding.is_float || format.bits <= 32) &&
                       (!format.encoding.is_unsigned || format.encoding.bytes == 1);
    if (!known || format.channels == 0 || format.channels > max_sound_channels ||
        format.sample_rate == 0) {
        return std::nullopt;
    }
    return format;
}

} // namespace

SoundResult read_aiff(std::span<const std::byte> file) {
    ByteReader reader(file);
    const auto form = reader.read_bytes(4);
    static_cast<void>(reader.read_bytes(4)); // The size is often wrong.
    const auto kind = reader.read_bytes(4);
    if (!kind || !is_chunk_id(*form, "FORM") ||
        (!is_chunk_id(*kind, "AIFF") && !is_chunk_id(*kind, "AIFC"))) {
        return {{}, "this isn't an AIFF file"};
    }
    // The chunks can have any order.
    std::optional<std::span<const std::byte>> common;
    std::optional<std::span<const std::byte>> data;
    while (!common || !data) {
        const auto id = reader.read_bytes(4);
        const auto size_bytes = reader.read_bytes(4);
        if (!id || !size_bytes) {
            break;
        }
        const auto size = number(*size_bytes);
        const auto chunk = *reader.read_bytes(
            static_cast<std::size_t>(std::min<std::uint64_t>(size, reader.remaining())));
        if (is_chunk_id(*id, "COMM")) {
            common = chunk;
        } else if (is_chunk_id(*id, "SSND")) {
            data = chunk;
        }
        if (size % 2 != 0) {
            static_cast<void>(reader.read_u8()); // Chunks are padded.
        }
    }
    constexpr std::size_t header_size = 8; // Where the sound begins, and the size of blocks.
    if (!data || data->size() < header_size) {
        return {{}, "the AIFF file has no sound"};
    }
    if (!common) {
        return {{}, "the AIFF file doesn't say what format it has"};
    }
    const auto format = read_format(*common, is_chunk_id(*kind, "AIFC"));
    if (!format) {
        return {{}, "the AIFF file has a format that isn't supported"};
    }
    const auto offset = number(data->first(4));
    auto bytes = data->subspan(header_size);
    bytes = bytes.subspan(static_cast<std::size_t>(std::min<std::uint64_t>(offset, bytes.size())));
    const auto wanted = format->frames * format->channels * format->encoding.bytes;
    bytes = bytes.first(static_cast<std::size_t>(std::min<std::uint64_t>(wanted, bytes.size())));

    Sound sound;
    sound.sample_rate = format->sample_rate;
    sound.channels = std::min(format->channels, 2U);
    sound.fits_16_bits = format->bits <= 16;
    sound.values = decode_sound(bytes, format->encoding, format->channels);
    if (sound.values.empty()) {
        return {{}, "the AIFF file has no sound"};
    }
    return {std::move(sound), {}};
}

} // namespace tracker::formats
