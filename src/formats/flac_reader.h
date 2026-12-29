#pragma once

#include "formats/sound.h"

#include <cstddef>
#include <span>

namespace tracker::formats {

/// Reads a FLAC file with 4 to 32 bits. Of more than two channels, the first two are kept. A file
/// that ends early gives what is there, but one with wrong contents or checksums is an error.
[[nodiscard]] SoundResult read_flac(std::span<const std::byte> file);

} // namespace tracker::formats
