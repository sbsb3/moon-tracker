#pragma once

#include "core/project.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

/// Where a MetaModule keeps the song that it plays, and the controllers that it has because of it.
/// docs/metamodule.md describes them.
namespace tracker::core::metamodule {

inline constexpr std::string_view type = "MetaModule";

/// Blocks of the module's data.
inline constexpr std::uint32_t song_block = 0;    ///< A whole song, in SunVox's format or ours.
inline constexpr std::uint32_t mapping_block = 1; ///< Module and controller, 16 bits each.
inline constexpr std::uint32_t options_block = 2; ///< Begins with the number of user controllers.
inline constexpr std::uint32_t first_name_block = 8;

inline constexpr std::size_t mapping_size = 4;
/// Controllers that every MetaModule has. Those that users define follow.
inline constexpr std::size_t fixed_controllers = 5;
inline constexpr std::size_t max_user_controllers = 96;

/// How many songs can be inside each other, with the outer one.
inline constexpr std::uint32_t max_songs = 8;

/// The song inside, or null.
[[nodiscard]] const ModuleData* find_song(const Module& module) noexcept;

} // namespace tracker::core::metamodule
