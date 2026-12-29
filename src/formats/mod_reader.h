#pragma once

#include "formats/xm_reader.h"

#include <cstddef>
#include <span>

namespace tracker::formats {

/// Whether this is a song of ProTracker or a similar program with 31 samples. Older songs, with 15
/// of them, have nothing by which they could be told from other files.
[[nodiscard]] bool is_mod(std::span<const std::byte> file);

/// Reads such a song. A file that ends early gives what is there, with an issue.
[[nodiscard]] ImportResult<XmSong> read_mod(std::span<const std::byte> file);

} // namespace tracker::formats
