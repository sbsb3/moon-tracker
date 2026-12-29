#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace tracker::formats {

/// Decompresses raw Deflate data (RFC 1951). Nullopt if it is damaged or doesn't have exactly
/// `size` bytes; never produces more than that.
[[nodiscard]] std::optional<std::vector<std::byte>> inflate(std::span<const std::byte> data,
                                                            std::size_t size);

} // namespace tracker::formats
