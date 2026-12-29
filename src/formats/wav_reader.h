#pragma once

#include "formats/sound.h"

#include <cstddef>
#include <span>

namespace tracker::formats {

/// Reads a WAV file with integers of 8, 16, 24 or 32 bits, or floats of 32 or 64. A file that is
/// cut short yields what is there. Of more than two channels, only the first two are used.
[[nodiscard]] SoundResult read_wav(std::span<const std::byte> file);

} // namespace tracker::formats
