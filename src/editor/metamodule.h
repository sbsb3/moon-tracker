#pragma once

#include "core/metamodule.h"
#include "core/project.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

/// Editing of the data that a MetaModule keeps: its song and the controllers that users define.
namespace tracker::editor {

struct UserController {
    std::string name; ///< Empty to show the name of what it changes. "@" and a digit is a color.
    std::uint32_t module = 0;     ///< Slot in the song inside. 0 is none.
    std::uint32_t controller = 1; ///< By its SunVox number.

    bool operator==(const UserController&) const = default;
};

/// Nothing if there is none, or if it can't be read.
[[nodiscard]] std::optional<core::Project> read_song_inside(const core::Module& module);
/// Puts a song file into the module, in SunVox's format or ours. The module's own controllers get
/// the song's settings. Returns why the file can't be used, or nothing.
[[nodiscard]] std::string write_song_inside(core::Module& module, std::vector<std::byte> file);

/// The song inside as it plays: with the values that the module's controllers give it, and with an
/// output. A new song if there is none yet, and nothing if it can't be read.
[[nodiscard]] std::optional<core::Project> open_song_inside(const core::Module& module);
/// Puts an edited song back in our own format, and its settings into the module's controllers.
/// Returns why that isn't possible, or nothing. The module is unchanged then.
[[nodiscard]] std::string store_song_inside(core::Module& module, const core::Project& song);

[[nodiscard]] std::vector<UserController> read_user_controllers(const core::Module& module);
/// Controllers whose target stays the same keep their values. The others get what the song has.
/// False if there are too many.
bool write_user_controllers(core::Module& module, std::span<const UserController> controllers);

} // namespace tracker::editor
