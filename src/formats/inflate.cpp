#include "formats/inflate.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

namespace tracker::formats {
namespace {

constexpr std::size_t max_code_length = 15;

/// Takes bits from the lowest one up. Past the end it returns zeros and sets failed().
class BitReader {
public:
    explicit BitReader(std::span<const std::byte> data) noexcept : data_(data) {}

    std::uint32_t bits(unsigned count) noexcept {
        while (available_ < count) {
            if (position_ == data_.size()) {
                failed_ = true;
                return 0;
            }
            buffer_ |= std::to_integer<std::uint32_t>(data_[position_++]) << available_;
            available_ += 8;
        }
        const auto result = buffer_ & ((1U << count) - 1U);
        buffer_ >>= count;
        available_ -= count;
        return result;
    }

    /// The bytes after the current one.
    std::optional<std::span<const std::byte>> bytes(std::size_t count) noexcept {
        // At most 7 bits are left over, all from the current byte.
        buffer_ = 0;
        available_ = 0;
        if (count > data_.size() - position_) {
            return std::nullopt;
        }
        const auto result = data_.subspan(position_, count);
        position_ += count;
        return result;
    }

    [[nodiscard]] bool failed() const noexcept { return failed_; }

private:
    std::span<const std::byte> data_;
    std::size_t position_ = 0;
    std::uint32_t buffer_ = 0;
    unsigned available_ = 0;
    bool failed_ = false;
};

/// A canonical Huffman code: how many codes each length has, and the symbols in code order.
class HuffmanCode {
public:
    /// False if the lengths ask for more codes than there are.
    bool build(std::span<const std::uint8_t> lengths) noexcept {
        counts_.fill(0);
        for (const auto length : lengths) {
            ++counts_[length];
        }
        counts_[0] = 0;
        std::array<std::uint16_t, max_code_length + 2> starts{};
        std::int32_t left = 1;
        for (std::size_t length = 1; length <= max_code_length; ++length) {
            left = left * 2 - counts_[length];
            if (left < 0) {
                return false;
            }
            starts[length + 1] = static_cast<std::uint16_t>(starts[length] + counts_[length]);
        }
        for (std::size_t symbol = 0; symbol < lengths.size(); ++symbol) {
            if (lengths[symbol] != 0) {
                symbols_[starts[lengths[symbol]]++] = static_cast<std::uint16_t>(symbol);
            }
        }
        return true;
    }

    /// Nullopt for bits that aren't a code.
    std::optional<std::uint32_t> read(BitReader& in) const noexcept {
        std::uint32_t code = 0;
        std::uint32_t first = 0;
        std::uint32_t index = 0;
        for (std::size_t length = 1; length <= max_code_length; ++length) {
            code |= in.bits(1);
            const std::uint32_t count = counts_[length];
            if (code < first + count) {
                return symbols_[index + (code - first)];
            }
            index += count;
            first = (first + count) << 1U;
            code <<= 1U;
        }
        return std::nullopt;
    }

private:
    std::array<std::uint16_t, max_code_length + 1> counts_{};
    std::array<std::uint16_t, 288> symbols_{};
};

class Inflater {
public:
    Inflater(std::span<const std::byte> data, std::size_t size) : in_(data), size_(size) {
        // The size comes from the file, so don't trust it with much memory yet.
        out_.reserve(std::min(size, data.size() * 4));
    }

    std::optional<std::vector<std::byte>> run() {
        bool last = false;
        while (!last) {
            last = in_.bits(1) != 0;
            const auto type = in_.bits(2);
            const bool ok = type == 0   ? copy_stored()
                            : type == 1 ? read_fixed_codes() && copy_compressed()
                            : type == 2 ? read_dynamic_codes() && copy_compressed()
                                        : false;
            if (!ok || in_.failed()) {
                return std::nullopt;
            }
        }
        return out_.size() == size_ ? std::optional(std::move(out_)) : std::nullopt;
    }

private:
    bool copy_stored() {
        const auto header = in_.bytes(4);
        if (!header) {
            return false;
        }
        const auto value = [&](std::size_t i) {
            return std::to_integer<std::uint32_t>((*header)[i]) |
                   std::to_integer<std::uint32_t>((*header)[i + 1]) << 8U;
        };
        const auto length = value(0);
        const auto data = in_.bytes(length);
        if (!data || value(2) != (length ^ 0xFFFFU) || length > size_ - out_.size()) {
            return false;
        }
        out_.insert(out_.end(), data->begin(), data->end());
        return true;
    }

    bool read_fixed_codes() {
        std::array<std::uint8_t, 288> lengths{};
        for (std::size_t i = 0; i < lengths.size(); ++i) {
            lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        }
        std::array<std::uint8_t, 30> distances{};
        distances.fill(5);
        return literals_.build(lengths) && distances_.build(distances);
    }

    bool read_dynamic_codes() {
        const std::size_t literal_count = in_.bits(5) + 257;
        const std::size_t distance_count = in_.bits(5) + 1;
        const std::size_t length_count = in_.bits(4) + 4;
        if (literal_count > 286 || distance_count > 30) {
            return false;
        }
        constexpr std::array<std::uint8_t, 19> order{16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                                     11, 4,  12, 3, 13, 2, 14, 1, 15};
        std::array<std::uint8_t, 19> code_lengths{};
        for (std::size_t i = 0; i < length_count; ++i) {
            code_lengths[order[i]] = static_cast<std::uint8_t>(in_.bits(3));
        }
        HuffmanCode code;
        if (!code.build(code_lengths)) {
            return false;
        }
        std::array<std::uint8_t, 286 + 30> lengths{};
        const auto total = literal_count + distance_count;
        for (std::size_t i = 0; i < total;) {
            const auto symbol = code.read(in_);
            if (!symbol || in_.failed()) {
                return false;
            }
            if (*symbol < 16) {
                lengths[i++] = static_cast<std::uint8_t>(*symbol);
                continue;
            }
            if (*symbol == 16 && i == 0) {
                return false;
            }
            const std::uint8_t repeated = *symbol == 16 ? lengths[i - 1] : std::uint8_t{0};
            const std::size_t count = *symbol == 16   ? 3 + in_.bits(2)
                                      : *symbol == 17 ? 3 + in_.bits(3)
                                                      : 11 + in_.bits(7);
            if (count > total - i) {
                return false;
            }
            std::fill_n(lengths.begin() + static_cast<std::ptrdiff_t>(i), count, repeated);
            i += count;
        }
        const auto all = std::span<const std::uint8_t>(lengths);
        return literals_.build(all.first(literal_count)) &&
               distances_.build(all.subspan(literal_count, distance_count));
    }

    bool copy_compressed() {
        constexpr std::array<std::uint16_t, 29> length_bases{
            3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
            31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        constexpr std::array<std::uint8_t, 29> length_bits{
            0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        constexpr std::array<std::uint16_t, 30> distance_bases{
            1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
            193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
        while (true) {
            const auto symbol = literals_.read(in_);
            if (!symbol || in_.failed()) {
                return false;
            }
            if (*symbol == 256) {
                return true;
            }
            if (*symbol < 256) {
                if (out_.size() == size_) {
                    return false;
                }
                out_.push_back(static_cast<std::byte>(*symbol));
                continue;
            }
            const auto length_index = *symbol - 257;
            if (length_index >= length_bases.size()) {
                return false;
            }
            const std::size_t length =
                length_bases[length_index] + in_.bits(length_bits[length_index]);
            const auto distance_index = distances_.read(in_);
            if (!distance_index) {
                return false;
            }
            const auto extra = *distance_index < 4 ? 0 : *distance_index / 2 - 1;
            const std::size_t distance = distance_bases[*distance_index] + in_.bits(extra);
            if (in_.failed() || distance > out_.size() || length > size_ - out_.size()) {
                return false;
            }
            // The two ranges may overlap, which repeats the bytes.
            for (std::size_t i = 0; i < length; ++i) {
                out_.push_back(out_[out_.size() - distance]);
            }
        }
    }

    BitReader in_;
    std::size_t size_;
    std::vector<std::byte> out_;
    HuffmanCode literals_;
    HuffmanCode distances_;
};

} // namespace

std::optional<std::vector<std::byte>> inflate(std::span<const std::byte> data, std::size_t size) {
    return Inflater(data, size).run();
}

} // namespace tracker::formats
