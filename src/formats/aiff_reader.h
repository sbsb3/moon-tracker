#pragma once

#include "formats/sound.h"

#include <cstddef>
#include <span>

namespace tracker::formats {

/// Reads an AIFF or AIFF-C file with integers of up to 32 bits, or floats of 32 or 64. Compressed
/// sound isn't supported. A file that is cut short yields what is there. Of more than two
/// channels, only the first two are used.
[[nodiscard]] SoundResult read_aiff(std::span<const std::byte> file);

} // namespace tracker::formats
