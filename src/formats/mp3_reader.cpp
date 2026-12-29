#include "formats/mp3_reader.h"

#include <dr_mp3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace tracker::formats {

namespace {

constexpr std::size_t max_values = std::size_t{1} << 28;

struct FrameHeader {
    std::uint32_t kind = 0; ///< The bits that stay the same in all frames.
    std::size_t bytes = 0;  ///< 0 if the header doesn't say.
};

std::optional<FrameHeader> read_header(std::span<const std::byte> bytes) {
    if (bytes.size() < 4) {
        return std::nullopt;
    }
    std::uint32_t bits = 0;
    for (const auto byte : bytes.first(4)) {
        bits = bits << 8 | std::to_integer<std::uint32_t>(byte);
    }
    const std::uint32_t version = bits >> 19 & 3; // 2.5, none, 2, 1.
    const std::uint32_t layer = 4 - (bits >> 17 & 3);
    const std::uint32_t bit_rate = bits >> 12 & 15;
    const std::uint32_t sample_rate = bits >> 10 & 3;
    if (bits >> 21 != 0x7FF || version == 1 || layer == 4 || bit_rate == 15 || sample_rate == 3) {
        return std::nullopt;
    }
    FrameHeader header;
    header.kind = bits & 0xFFFE0C00U;
    if (bit_rate == 0) {
        return header;
    }
    // In kbit/s. The rows are layers 1 to 3 of version 1, layer 1 of the others, and the rest.
    constexpr std::array<std::array<std::uint16_t, 14>, 5> bit_rates{{
        {32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448},
        {32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384},
        {32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320},
        {32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256},
        {8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160},
    }};
    constexpr std::array<std::uint32_t, 3> sample_rates{44100, 48000, 32000};
    const std::size_t row = version == 3 ? layer - 1 : layer == 1 ? 3 : 4;
    const std::uint32_t rate = sample_rates[sample_rate] >> (version == 3   ? 0
                                                             : version == 2 ? 1
                                                                            : 2);
    const std::uint32_t bytes_per_second = bit_rates[row][bit_rate - 1] * 125U;
    const std::uint32_t padding = bits >> 9 & 1;
    if (layer == 1) {
        header.bytes = (std::size_t{12} * bytes_per_second * 8 / rate + padding) * 4;
    } else {
        const std::uint32_t frames = layer == 3 && version != 3 ? 576 : 1152;
        header.bytes = std::size_t{frames} * bytes_per_second / rate + padding;
    }
    return header;
}

} // namespace

bool is_mp3(std::span<const std::byte> file) {
    if (file.size() >= 3 && is_chunk_id(file.first(3), "ID3")) {
        return true;
    }
    // Some files begin with silence of another kind.
    while (!file.empty() && file.front() == std::byte{0}) {
        file = file.subspan(1);
    }
    const auto header = read_header(file);
    if (!header) {
        return false;
    }
    if (header->bytes == 0 || header->bytes >= file.size()) {
        return header->bytes == file.size();
    }
    const auto next = read_header(file.subspan(header->bytes));
    return next && next->kind == header->kind;
}

SoundResult read_mp3(std::span<const std::byte> file) {
    struct Close {
        void operator()(drmp3* decoder) const noexcept {
            drmp3_uninit(decoder);
            delete decoder;
        }
    };
    auto fresh = std::make_unique<drmp3>();
    if (drmp3_init_memory(fresh.get(), file.data(), file.size(), nullptr) == DRMP3_FALSE) {
        return {{}, "the MP3 file has no sound"};
    }
    const std::unique_ptr<drmp3, Close> decoder(fresh.release());
    Sound sound;
    sound.sample_rate = decoder->sampleRate;
    sound.channels = decoder->channels;
    if (sound.channels < 1 || sound.channels > 2 || sound.sample_rate == 0) {
        return {{}, "the MP3 file has a format that isn't supported"};
    }
    std::array<float, std::size_t{DRMP3_MAX_SAMPLES_PER_FRAME}> values{};
    for (;;) {
        // Never beyond the end of a frame, because the next one can have another format.
        const auto wanted =
            std::clamp<drmp3_uint32>(decoder->pcmFramesRemainingInMP3Frame, 1, 1152);
        const auto frames = static_cast<std::size_t>(
            drmp3_read_pcm_frames_f32(decoder.get(), wanted, values.data()));
        if (frames == 0 || decoder->mp3FrameChannels != sound.channels ||
            decoder->mp3FrameSampleRate != sound.sample_rate) {
            break;
        }
        const auto count = frames * sound.channels;
        if (count > max_values - sound.values.size()) {
            return {{}, "the MP3 file is too long"};
        }
        for (const float value : std::span(values).first(count)) {
            constexpr float limit = 65536.0F;
            sound.values.push_back(std::isfinite(value) ? std::clamp(value, -limit, limit) : 0.0F);
        }
    }
    if (sound.values.empty()) {
        return {{}, "the MP3 file has no sound"};
    }
    return {std::move(sound), {}};
}

} // namespace tracker::formats
