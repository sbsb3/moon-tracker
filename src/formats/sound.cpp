#include "formats/sound.h"

#include "formats/aiff_reader.h"
#include "formats/flac_reader.h"
#include "formats/mp3_reader.h"
#include "formats/ogg_reader.h"
#include "formats/wav_reader.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <utility>

namespace tracker::formats {

namespace {

float decode_value(std::span<const std::byte> bytes, const SoundEncoding& encoding) {
    std::uint64_t bits = 0;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        const auto place = encoding.big_endian ? bytes.size() - 1 - i : i;
        bits |= std::uint64_t{std::to_integer<std::uint8_t>(bytes[i])} << (8 * place);
    }
    if (encoding.is_float) {
        constexpr double limit = 65536.0;
        const double value = bytes.size() == 4
                                 ? double{std::bit_cast<float>(static_cast<std::uint32_t>(bits))}
                                 : std::bit_cast<double>(bits);
        return std::isfinite(value) ? static_cast<float>(std::clamp(value, -limit, limit)) : 0.0F;
    }
    // Moves the sign to the top bit. Unsigned values have their middle where that changes.
    const auto shifted = static_cast<std::uint32_t>(bits << (32 - 8 * bytes.size())) ^
                         (encoding.is_unsigned ? 0x80000000U : 0U);
    return static_cast<float>(static_cast<double>(static_cast<std::int32_t>(shifted)) /
                              2147483648.0);
}

} // namespace

bool is_known_sound(std::span<const std::byte> file) {
    const auto id = file.first(std::min<std::size_t>(file.size(), 4));
    return is_chunk_id(id, "RIFF") || is_chunk_id(id, "FORM") || is_chunk_id(id, "fLaC") ||
           is_chunk_id(id, "OggS") || is_mp3(file);
}

SoundResult read_sound(std::span<const std::byte> file) {
    const auto id = file.first(std::min<std::size_t>(file.size(), 4));
    if (is_chunk_id(id, "RIFF")) {
        return read_wav(file);
    }
    if (is_chunk_id(id, "FORM")) {
        return read_aiff(file);
    }
    if (is_chunk_id(id, "fLaC")) {
        return read_flac(file);
    }
    if (is_chunk_id(id, "OggS")) {
        return read_ogg(file);
    }
    if (is_mp3(file)) {
        return read_mp3(file);
    }
    return {{}, "this is no WAV, AIFF, FLAC, OGG or MP3 file"};
}

SoundResult read_raw_sound(std::span<const std::byte> file, const RawFormat& format) {
    const auto& encoding = format.encoding;
    const bool known = encoding.is_float ? encoding.bytes == 4 || encoding.bytes == 8
                                         : encoding.bytes >= 1 && encoding.bytes <= 4;
    if (!known || format.channels == 0 || format.channels > max_sound_channels ||
        format.sample_rate == 0 || format.sample_rate > max_sound_rate) {
        return {{}, "this format isn't supported"};
    }
    Sound sound;
    sound.sample_rate = format.sample_rate;
    sound.channels = std::min(format.channels, 2U);
    sound.fits_16_bits = !encoding.is_float && encoding.bytes <= 2;
    sound.values = decode_sound(file.subspan(std::min(format.skipped_bytes, file.size())), encoding,
                                format.channels);
    if (sound.values.empty()) {
        return {{}, "there is no whole frame in the file"};
    }
    return {std::move(sound), {}};
}

std::vector<float> decode_sound(std::span<const std::byte> bytes, const SoundEncoding& encoding,
                                std::uint32_t channels) {
    const std::size_t value_size = encoding.bytes;
    const std::size_t frame_size = value_size * channels;
    const std::size_t frames = bytes.size() / frame_size;
    const std::size_t kept = std::min(channels, 2U);
    std::vector<float> values;
    values.reserve(frames * kept);
    for (std::size_t frame = 0; frame < frames; ++frame) {
        for (std::size_t channel = 0; channel < kept; ++channel) {
            values.push_back(decode_value(
                bytes.subspan(frame * frame_size + channel * value_size, value_size), encoding));
        }
    }
    return values;
}

bool is_chunk_id(std::span<const std::byte> bytes, std::string_view id) {
    return std::ranges::equal(bytes, std::as_bytes(std::span(id)));
}

} // namespace tracker::formats
