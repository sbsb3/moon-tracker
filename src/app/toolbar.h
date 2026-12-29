#pragma once

#include "app/shortcuts.h"

#include <imgui.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace tracker::app {

/// Upper: with the play buttons. Lower: above the timeline. Floating: a window of its own.
enum class ToolbarPlace : std::uint8_t { upper, lower, floating, count };
inline constexpr std::size_t toolbar_count = static_cast<std::size_t>(ToolbarPlace::count);

enum class ToolbarElement : std::uint8_t {
    action,
    chord,     ///< Does what the shortcut does.
    duplicate, ///< Whatever is selected.
    volume,
    short_volume,
    level,
    tempo,
    tempo_and_ticks,
    clock,
    state, ///< Whether the song plays, and where.
    load,
    module_load, ///< The same, and a click lists the modules.
};

struct ToolbarItem {
    ToolbarElement element = ToolbarElement::action;
    Action action = Action::count;
    ImGuiKeyChord chord = 0;
    std::string label;       ///< Empty for the icon or the name of the action.
    bool from_right = false; ///< Added at the right, beside the one before.

    bool operator==(const ToolbarItem&) const = default;
};

struct Toolbar {
    static constexpr std::size_t max_text = 500;

    std::vector<ToolbarItem> items;
    std::vector<std::string> unknown; ///< Names that mean nothing.
};

/// Reads names separated by commas, as SunVox has them:
/// - "<" and ">" say from which side the next ones are added,
/// - "play" or "cut" is one of the elements,
/// - "song.new" is the ID of an action and "ctrl+o" a shortcut, both with "/Label" if wanted.
[[nodiscard]] Toolbar parse_toolbar(std::string_view text);
[[nodiscard]] std::string_view default_toolbar(ToolbarPlace place);

struct ToolbarName {
    std::string_view name;
    ToolbarElement element = ToolbarElement::action;
    Action action = Action::count;
    const char* help = "";
};
[[nodiscard]] const std::vector<ToolbarName>& toolbar_names();

/// What the user wants in them.
struct ToolbarSettings {
    std::array<std::string, toolbar_count> texts{
        std::string(default_toolbar(ToolbarPlace::upper)),
        std::string(default_toolbar(ToolbarPlace::lower)),
        std::string(default_toolbar(ToolbarPlace::floating))};
    bool floating = false; ///< Whether it is visible.

    bool operator==(const ToolbarSettings&) const = default;
};

} // namespace tracker::app
