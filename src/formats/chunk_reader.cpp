#include "formats/chunk_reader.h"

namespace tracker::formats {

std::optional<Chunk> ChunkReader::next() noexcept {
    if (truncated_ || reader_.remaining() == 0) {
        return std::nullopt;
    }
    const auto id = reader_.read_bytes(4);
    const auto size = id ? reader_.read_u32() : std::nullopt;
    const auto data = size ? reader_.read_bytes(*size) : std::nullopt;
    if (!data) {
        truncated_ = true;
        return std::nullopt;
    }
    Chunk chunk;
    for (std::size_t i = 0; i < chunk.id.size(); ++i) {
        chunk.id[i] = static_cast<char>(std::to_integer<unsigned char>((*id)[i]));
    }
    chunk.data = *data;
    chunk.offset = offset_;
    offset_ = reader_.position();
    return chunk;
}

} // namespace tracker::formats
