#pragma once

#include "core/project.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>

namespace tracker::editor {

inline constexpr std::string_view vorbis_player_type = "Vorbis player";

/// Gives a Vorbis player an OGG file, and tunes it so that C-5 plays the file at its own speed.
/// Returns a problem, and changes nothing then.
[[nodiscard]] std::string write_vorbis_file(core::Module& module, std::span<const std::byte> file);

/// The file of a Vorbis player, or nothing.
[[nodiscard]] std::span<const std::byte> vorbis_file(const core::Module& module);

} // namespace tracker::editor
