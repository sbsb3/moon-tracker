#include "formats/flac_reader.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

// Written from the specification, RFC 9639.
namespace tracker::formats {

namespace {

/// A few bytes can stand for a whole block of silence, so the size of the file is no limit.
constexpr std::size_t max_values = std::size_t{1} << 28;
constexpr std::uint32_t max_order = 32;

/// Takes bits from the highest one down. Past the end it returns zeros and sets failed().
class BitReader {
public:
    explicit BitReader(std::span<const std::byte> data) noexcept : data_(data) {}

    /// Up to 56 bits.
    std::uint64_t bits(std::uint32_t count) noexcept {
        while (available_ < count) {
            if (!load()) {
                return 0;
            }
        }
        available_ -= count;
        return buffer_ >> available_ & ((std::uint64_t{1} << count) - 1);
    }

    std::int64_t signed_bits(std::uint32_t count) noexcept {
        if (count == 0) {
            return 0;
        }
        const auto sign = std::uint64_t{1} << (count - 1);
        return static_cast<std::int64_t>(bits(count) ^ sign) - static_cast<std::int64_t>(sign);
    }

    /// How many zeros there are before the next one, which is taken too.
    std::uint64_t zeros() noexcept {
        std::uint64_t count = 0;
        for (;;) {
            const auto rest = buffer_ & ((std::uint64_t{1} << available_) - 1);
            if (rest != 0) {
                const auto width = static_cast<std::uint32_t>(std::bit_width(rest));
                count += available_ - width;
                available_ = width - 1;
                return count;
            }
            count += available_;
            available_ = 0;
            if (!load()) {
                return 0;
            }
        }
    }

    /// Leaves out the rest of a byte that was begun.
    void align() noexcept { available_ -= available_ % 8; }
    /// The next byte, after align().
    [[nodiscard]] std::size_t position() const noexcept { return position_ - available_ / 8; }
    [[nodiscard]] bool failed() const noexcept { return failed_; }

private:
    bool load() noexcept {
        if (position_ == data_.size()) {
            failed_ = true;
            available_ = 0;
            return false;
        }
        buffer_ = buffer_ << 8 | std::to_integer<std::uint64_t>(data_[position_++]);
        available_ += 8;
        return true;
    }

    std::span<const std::byte> data_;
    std::size_t position_ = 0;
    std::uint64_t buffer_ = 0; ///< Only the lowest bits are still to be read.
    std::uint32_t available_ = 0;
    bool failed_ = false;
};

/// The remainder of a division by a polynomial, with the highest bit first.
std::uint32_t checksum(std::span<const std::byte> bytes, std::uint32_t width,
                       std::uint32_t polynomial) {
    std::array<std::uint32_t, 256> table{};
    const std::uint32_t top = 1U << (width - 1);
    const std::uint32_t mask = (1U << width) - 1;
    for (std::uint32_t i = 0; i < table.size(); ++i) {
        std::uint32_t value = i << (width - 8);
        for (int bit = 0; bit < 8; ++bit) {
            value = (value << 1 ^ ((value & top) != 0 ? polynomial : 0U)) & mask;
        }
        table[i] = value;
    }
    std::uint32_t value = 0;
    for (const auto byte : bytes) {
        value = (value << 8 ^ table[value >> (width - 8) ^ std::to_integer<std::uint32_t>(byte)]) &
                mask;
    }
    return value;
}

struct StreamInfo {
    std::uint32_t sample_rate = 0;
    std::uint32_t channels = 0;
    std::uint32_t bits = 0;
    std::uint64_t frames = 0; ///< For each channel; 0 if unknown.
};

struct BlockHeader {
    std::uint32_t frames = 0;
    std::uint32_t channels = 0;
    std::uint32_t assignment = 0; ///< As in the file: 8 to 10 store a difference.
};

enum class Status : std::uint8_t {
    good,
    ended,   ///< The file ends in the middle.
    unknown, ///< No block begins here.
    damaged,
};

class Decoder {
public:
    Decoder(std::span<const std::byte> bytes, const StreamInfo& info)
        : bytes_(bytes), info_(info) {}

    /// Decodes the next block into channels().
    Status next() {
        BitReader reader(bytes_);
        BlockHeader header;
        auto status = read_header(reader, header);
        if (status != Status::good) {
            return status;
        }
        for (std::uint32_t channel = 0; channel < header.channels; ++channel) {
            const bool is_difference = (channel == 1 && header.assignment == 8) ||
                                       (channel == 0 && header.assignment == 9) ||
                                       (channel == 1 && header.assignment == 10);
            channels_[channel].resize(header.frames);
            const bool good =
                read_channel(reader, channels_[channel], info_.bits + (is_difference ? 1U : 0U));
            if (reader.failed()) {
                return Status::ended;
            }
            if (!good) {
                return Status::damaged;
            }
        }
        reader.align();
        const auto end = reader.position();
        const auto expected = reader.bits(16);
        if (reader.failed()) {
            return Status::ended;
        }
        if (!matches(checksum(bytes_.first(end), 16, 0x8005), expected)) {
            return Status::damaged;
        }
        join_channels(header.assignment);
        bytes_ = bytes_.subspan(end + 2);
        return Status::good;
    }

    [[nodiscard]] const std::vector<std::int64_t>& channel(std::size_t number) const {
        return channels_[number];
    }

private:
    static bool matches(std::uint64_t checksum, std::uint64_t expected) {
#ifdef FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION
        // Otherwise nearly every change by the fuzzer would end here.
        static_cast<void>(checksum);
        static_cast<void>(expected);
        return true;
#else
        return checksum == expected;
#endif
    }

    Status read_header(BitReader& reader, BlockHeader& header) const {
        constexpr std::uint32_t sync = 0x7FFC; // With a bit that is always 0.
        const auto begin = reader.bits(15);
        if (reader.failed()) {
            return Status::ended;
        }
        if (begin != sync) {
            return Status::unknown;
        }
        static_cast<void>(reader.bits(1)); // Whether all blocks have the same size.
        const auto size = static_cast<std::uint32_t>(reader.bits(4));
        const auto rate = reader.bits(4);
        header.assignment = static_cast<std::uint32_t>(reader.bits(4));
        const auto depth = reader.bits(3);
        const auto reserved = reader.bits(1);
        // The number of the block, coded like a character of UTF-8 with up to 7 bytes.
        const auto lead = static_cast<std::uint8_t>(reader.bits(8));
        const auto length = std::countl_one(lead);
        for (int i = 1; i < length; ++i) {
            static_cast<void>(reader.bits(8));
        }
        header.frames = size == 1   ? 192
                        : size <= 5 ? 576U << (size - 2) % 4
                        : size == 6 ? static_cast<std::uint32_t>(reader.bits(8)) + 1
                        : size == 7 ? static_cast<std::uint32_t>(reader.bits(16)) + 1
                                    : 256U << (size - 8);
        // The rate at the beginning of the file counts.
        static_cast<void>(reader.bits(rate == 12 ? 8 : rate == 13 || rate == 14 ? 16 : 0));
        const auto end = reader.position();
        const auto expected = reader.bits(8);
        if (reader.failed()) {
            return Status::ended;
        }
        constexpr std::array<std::uint32_t, 8> depths{0, 8, 12, 0, 16, 20, 24, 32};
        header.channels = header.assignment < 8 ? header.assignment + 1 : 2;
        const bool known = size != 0 && rate != 15 && header.assignment <= 10 && depth != 3 &&
                           reserved == 0 && length != 1 && length != 8;
        if (!known || !matches(checksum(bytes_.first(end), 8, 0x07), expected) ||
            header.channels != info_.channels || (depth != 0 && depths[depth] != info_.bits)) {
            return Status::damaged;
        }
        return Status::good;
    }

    static bool read_channel(BitReader& reader, std::span<std::int64_t> values,
                             std::uint32_t bits) {
        if (reader.bits(1) != 0) {
            return false;
        }
        const auto type = static_cast<std::uint32_t>(reader.bits(6));
        std::uint64_t unused = 0; // Lowest bits that are 0 in every value.
        if (reader.bits(1) != 0) {
            unused = reader.zeros() + 1;
        }
        if (unused >= bits) {
            return false;
        }
        bits -= static_cast<std::uint32_t>(unused);
        bool good = true;
        if (type == 0) {
            std::ranges::fill(values, reader.signed_bits(bits));
        } else if (type == 1) {
            for (auto& value : values) {
                value = reader.signed_bits(bits);
            }
        } else if (type >= 8 && type <= 12) {
            // Continues a polynomial through the last values.
            constexpr std::array<std::array<std::int64_t, 4>, 5> fixed{
                {{{}}, {{1}}, {{2, -1}}, {{3, -3, 1}}, {{4, -6, 4, -1}}}};
            const std::uint32_t order = type - 8;
            good = read_start(reader, values, order, bits) &&
                   read_residual(reader, values, order) &&
                   predict(values, std::span(fixed[order]).first(order), 0, bits);
        } else if (type >= 32) {
            const std::uint32_t order = type - 31;
            std::array<std::int64_t, max_order> factors{};
            good = read_start(reader, values, order, bits);
            const auto precision = static_cast<std::uint32_t>(reader.bits(4)) + 1;
            const auto shift = reader.signed_bits(5);
            for (std::uint32_t i = 0; i < order; ++i) {
                factors[i] = reader.signed_bits(precision);
            }
            good = good && precision < 16 && shift >= 0 && read_residual(reader, values, order) &&
                   predict(values, std::span(factors).first(order),
                           static_cast<std::uint32_t>(shift), bits);
        } else {
            return false;
        }
        if (good && unused > 0) {
            for (auto& value : values) {
                value *= std::int64_t{1} << unused;
            }
        }
        return good;
    }

    static bool read_start(BitReader& reader, std::span<std::int64_t> values, std::uint32_t order,
                           std::uint32_t bits) {
        if (order > values.size()) {
            return false;
        }
        for (auto& value : values.first(order)) {
            value = reader.signed_bits(bits);
        }
        return true;
    }

    /// What the prediction misses, for all values but the first ones.
    static bool read_residual(BitReader& reader, std::span<std::int64_t> values,
                              std::uint32_t order) {
        const auto method = reader.bits(2);
        const auto part_bits = static_cast<std::uint32_t>(reader.bits(4));
        const std::size_t part = values.size() >> part_bits;
        if (method > 1 || part << part_bits != values.size() || part < order) {
            return false;
        }
        const std::uint32_t parameter_bits = method == 0 ? 4 : 5;
        const std::uint32_t escape = (1U << parameter_bits) - 1;
        for (std::size_t first = 0; first < values.size(); first += part) {
            const auto parameter = static_cast<std::uint32_t>(reader.bits(parameter_bits));
            const auto now = values.subspan(first, part).subspan(first == 0 ? order : 0);
            if (parameter == escape) {
                const auto width = static_cast<std::uint32_t>(reader.bits(5));
                for (auto& value : now) {
                    value = reader.signed_bits(width);
                }
            } else {
                for (auto& value : now) {
                    const auto high = reader.zeros();
                    if (high > 0xFFFFFFFFU >> parameter) {
                        return false;
                    }
                    const auto folded = high << parameter | reader.bits(parameter);
                    // 0, -1, 1, -2, 2 and so on.
                    value = static_cast<std::int64_t>(folded >> 1) ^
                            -static_cast<std::int64_t>(folded & 1);
                }
            }
            if (reader.failed()) {
                return false;
            }
        }
        return true;
    }

    /// Adds a sum of the previous values, the latest first, to each residual. False if a value
    /// gets too large; the check also keeps the sums far from overflowing.
    static bool predict(std::span<std::int64_t> values, std::span<const std::int64_t> factors,
                        std::uint32_t shift, std::uint32_t bits) {
        const auto limit = std::int64_t{1} << (bits - 1);
        for (std::size_t i = factors.size(); i < values.size(); ++i) {
            std::int64_t sum = 0;
            for (std::size_t j = 0; j < factors.size(); ++j) {
                sum += factors[j] * values[i - 1 - j];
            }
            values[i] += sum >> shift;
            if (values[i] < -limit || values[i] >= limit) {
                return false;
            }
        }
        return true;
    }

    void join_channels(std::uint32_t assignment) {
        if (assignment < 8) {
            return;
        }
        for (std::size_t i = 0; i < channels_[0].size(); ++i) {
            auto& first = channels_[0][i];
            auto& second = channels_[1][i];
            if (assignment == 8) { // Left, and left minus right.
                second = first - second;
            } else if (assignment == 9) { // Left minus right, and right.
                first += second;
            } else { // The middle, without its lowest bit, and left minus right.
                const auto sum = first * 2 + (second & 1);
                first = (sum + second) >> 1;
                second = (sum - second) >> 1;
            }
        }
    }

    std::span<const std::byte> bytes_; ///< From the next block on.
    StreamInfo info_;
    std::array<std::vector<std::int64_t>, 8> channels_;
};

} // namespace

SoundResult read_flac(std::span<const std::byte> file) {
    if (file.size() < 4 || !is_chunk_id(file.first(4), "fLaC")) {
        return {{}, "this isn't a FLAC file"};
    }
    auto rest = file.subspan(4);
    std::optional<StreamInfo> info;
    for (bool last = false; !last;) {
        constexpr std::size_t header_size = 4;
        constexpr std::size_t info_size = 34;
        BitReader header(rest);
        last = header.bits(1) != 0;
        const auto type = header.bits(7);
        const auto size = static_cast<std::size_t>(header.bits(24));
        if (header.failed() || size > rest.size() - header_size) {
            return {{}, "the FLAC file has no sound"};
        }
        if (type == 0 && size >= info_size && !info) {
            BitReader reader(rest.subspan(header_size, size));
            static_cast<void>(reader.bits(32)); // The sizes of the blocks, in frames
            static_cast<void>(reader.bits(48)); // and in bytes.
            info.emplace();
            info->sample_rate = static_cast<std::uint32_t>(reader.bits(20));
            info->channels = static_cast<std::uint32_t>(reader.bits(3)) + 1;
            info->bits = static_cast<std::uint32_t>(reader.bits(5)) + 1;
            info->frames = reader.bits(36);
        }
        rest = rest.subspan(header_size + size);
    }
    if (!info || info->sample_rate == 0 || info->sample_rate > max_sound_rate || info->bits < 4) {
        return {{}, "the FLAC file has a format that isn't supported"};
    }

    Sound sound;
    sound.sample_rate = info->sample_rate;
    sound.channels = std::min(info->channels, 2U);
    sound.fits_16_bits = info->bits <= 16;
    const auto scale = 1.0 / static_cast<double>(std::uint64_t{1} << (info->bits - 1));
    Decoder decoder(rest, *info);
    while (info->frames == 0 || sound.frames() < info->frames) {
        const auto status = decoder.next();
        // Other data can follow the sound if nothing says how long that is.
        if (status == Status::ended || (status == Status::unknown && info->frames == 0)) {
            break;
        }
        if (status != Status::good) {
            return {{}, "the FLAC file is damaged"};
        }
        std::size_t frames = decoder.channel(0).size();
        if (info->frames != 0) {
            frames = static_cast<std::size_t>(
                std::min<std::uint64_t>(frames, info->frames - sound.frames()));
        }
        if (frames * sound.channels > max_values - sound.values.size()) {
            return {{}, "the FLAC file is too long"};
        }
        for (std::size_t frame = 0; frame < frames; ++frame) {
            for (std::size_t channel = 0; channel < sound.channels; ++channel) {
                sound.values.push_back(static_cast<float>(
                    static_cast<double>(decoder.channel(channel)[frame]) * scale));
            }
        }
    }
    if (sound.values.empty()) {
        return {{}, "the FLAC file has no sound"};
    }
    return {std::move(sound), {}};
}

} // namespace tracker::formats
