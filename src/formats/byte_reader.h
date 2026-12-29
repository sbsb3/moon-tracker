#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace tracker::formats {

/// Bounds-checked little-endian reader over untrusted bytes.
///
/// It doesn't own the data. A read that would pass the end returns nullopt and leaves the
/// position unchanged.
class ByteReader {
public:
    explicit ByteReader(std::span<const std::byte> data) noexcept : data_(data) {}

    [[nodiscard]] std::size_t position() const noexcept { return position_; }
    [[nodiscard]] std::size_t remaining() const noexcept { return data_.size() - position_; }

    [[nodiscard]] std::optional<std::uint8_t> read_u8() noexcept;
    [[nodiscard]] std::optional<std::uint16_t> read_u16() noexcept;
    [[nodiscard]] std::optional<std::uint32_t> read_u32() noexcept;

    /// The returned span points into the original data.
    [[nodiscard]] std::optional<std::span<const std::byte>> read_bytes(std::size_t count) noexcept;

private:
    std::span<const std::byte> data_;
    std::size_t position_ = 0;
};

} // namespace tracker::formats
