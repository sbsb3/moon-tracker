#pragma once

#include <imgui.h>

#include <cstdint>

namespace tracker::app {

/// Drawn as shapes, so that they are sharp at every size.
enum class Icon : std::uint8_t {
    main_menu,
    menu,
    undo,
    redo,
    play,
    play_from_start,
    play_pattern,
    stop,
    select,
    navigate,
    record,
    larger,
    smaller,
    cut,
    copy,
    paste,
    duplicate
};

void draw_icon(ImDrawList& list, Icon icon, ImVec2 position, float size, ImU32 color);

/// A square button, as high as a text field.
bool icon_button(const char* id, Icon icon);

} // namespace tracker::app
