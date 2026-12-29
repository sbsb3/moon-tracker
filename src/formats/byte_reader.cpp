#include "formats/byte_reader.h"

namespace tracker::formats {

std::optional<std::span<const std::byte>> ByteReader::read_bytes(std::size_t count) noexcept {
    // Compare with what is left; position_ + count could overflow.
    if (count > remaining()) {
        return std::nullopt;
    }
    const auto bytes = data_.subspan(position_, count);
    position_ += count;
    return bytes;
}

std::optional<std::uint8_t> ByteReader::read_u8() noexcept {
    const auto bytes = read_bytes(1);
    if (!bytes) {
        return std::nullopt;
    }
    return std::to_integer<std::uint8_t>((*bytes)[0]);
}

std::optional<std::uint16_t> ByteReader::read_u16() noexcept {
    const auto bytes = read_bytes(2);
    if (!bytes) {
        return std::nullopt;
    }
    return static_cast<std::uint16_t>(std::to_integer<unsigned>((*bytes)[0]) |
                                      std::to_integer<unsigned>((*bytes)[1]) << 8U);
}

std::optional<std::uint32_t> ByteReader::read_u32() noexcept {
    const auto bytes = read_bytes(4);
    if (!bytes) {
        return std::nullopt;
    }
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        value |= std::to_integer<std::uint32_t>((*bytes)[i]) << (8U * i);
    }
    return value;
}

} // namespace tracker::formats
