#pragma once

#include "formats/sound.h"

#include <cstddef>
#include <span>

namespace tracker::formats {

/// Whether a file begins like an MP3 file: with a tag, or with a frame that another one follows.
[[nodiscard]] bool is_mp3(std::span<const std::byte> file);

/// Reads an MP3 file, or one of MPEG audio layer 1 or 2. The silence that encoders add is left out
/// if the file says how long it is.
[[nodiscard]] SoundResult read_mp3(std::span<const std::byte> file);

} // namespace tracker::formats
