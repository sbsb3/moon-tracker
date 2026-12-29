#pragma once

#include "formats/sound.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace tracker::formats {

/// Reads an OGG file with Vorbis sound. Of several streams, the first one is used. Of more than two
/// channels, the left and right one are kept. A file that ends early gives what is there.
[[nodiscard]] SoundResult read_ogg(std::span<const std::byte> file);

struct OggInfo {
    std::uint32_t sample_rate = 0;
    std::uint32_t channels = 0;
    double seconds = 0.0; ///< As the file says.
};
/// What a file says about its sound, without decoding it. Nothing if it has no Vorbis sound.
[[nodiscard]] std::optional<OggInfo> read_ogg_info(std::span<const std::byte> file);

} // namespace tracker::formats
