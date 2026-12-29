#pragma once

#include "core/project.h"
#include "formats/byte_reader.h"

#include <cstddef>
#include <optional>
#include <span>

namespace tracker::formats {

struct Chunk {
    core::ChunkId id{};
    std::span<const std::byte> data; ///< Points into the original file.
    std::size_t offset = 0;          ///< Of the chunk's ID.
};

/// Splits a SunVox file into chunks: a 4-byte ID, a u32 size, then that many bytes.
class ChunkReader {
public:
    explicit ChunkReader(std::span<const std::byte> file) noexcept : reader_(file) {}

    /// Nullopt at the end of the file, or at a chunk that is cut short; see truncated().
    [[nodiscard]] std::optional<Chunk> next() noexcept;

    [[nodiscard]] bool truncated() const noexcept { return truncated_; }
    /// Start of the next chunk, or of the one that is cut short.
    [[nodiscard]] std::size_t offset() const noexcept { return offset_; }

private:
    ByteReader reader_;
    std::size_t offset_ = 0;
    bool truncated_ = false;
};

} // namespace tracker::formats
