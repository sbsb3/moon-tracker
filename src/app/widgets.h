#pragma once

#include "app/theme.h"
#include "core/project.h"
#include "modules/module.h"

#include <imgui.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

/// Small additions to Dear ImGui.
namespace tracker::app {

/// The text of a name for a widget that shows it as a label; it is never taken as a format.
void text(const std::string& value);

/// A number that is typed or stepped. True once the user has finished, so that a half-typed number
/// has no effect.
bool edit_number(const char* label, std::int32_t& value, std::int32_t min, std::int32_t max,
                 float width);

/// A MIDI channel, counted from 1, with 0 for all of them. True if another one was chosen.
bool edit_channel(const char* label, std::uint8_t& channel);

/// A line of text. True after every change.
bool edit_text(const char* label, std::string& value, float width);

/// Three fields and a button that opens a colour picker. True after every change.
bool edit_color(const char* label, core::Color& color);
/// The same for a theme, with a fourth field if it can be translucent.
bool edit_color(const char* label, PackedColor& color, bool translucent);

/// A list of names, of which `value` is the number. True if the user has chosen another one. The
/// names are taken as labels, so they must be our own.
bool choose(const char* label, std::int32_t& value, std::span<const std::string> names,
            bool show_value = true);

/// The names of a controller's values, if its unit lists all of them: "off/on", or "line, line/2"
/// where a name has a slash in it.
[[nodiscard]] std::vector<std::string> value_names(const modules::ControllerInfo& info);

/// A button as high as a field, whose text is never taken as an ID or a format.
bool text_button(const char* id, const std::string& value, float width);
[[nodiscard]] float text_button_width(const std::string& value);

/// How far a level meter goes, from 0 to 1. It shows -60 dB to 0 dB.
[[nodiscard]] float meter_length(float peak);

/// Puts the next item on the same line if this much space is left, and on a new one otherwise.
void same_line_if(float width);

/// Moves to the same line. False if less than `width` is left there: leave the item out then. End
/// the row with end_row().
[[nodiscard]] bool fits(float width);
void end_row();

/// Draws a text that is cut off at the given width.
void draw_text(ImDrawList& list, ImVec2 position, ImU32 color, const std::string& value,
               float width);

/// The colour for text on this one: that of the theme's text or background.
[[nodiscard]] ImU32 text_on(const Theme& theme, ImU32 color);
/// More transparent by this factor.
[[nodiscard]] ImU32 with_alpha(ImU32 color, float alpha);

/// Begins a dialog in the middle of the window, if it is open. End it with ImGui::EndPopup().
[[nodiscard]] bool begin_dialog(const char* name);
/// Escape in a dialog, but not the key press that has just opened it.
[[nodiscard]] bool cancelled();
/// A button that also answers to its number, counted from 1. The first one is "yes" and the last
/// one "no".
bool dialog_button(const char* label, int number, bool last);

} // namespace tracker::app
