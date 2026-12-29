#include "app/icons.h"
#include "app/settings.h"
#include "app/views.h"
#include "app/widgets.h"
#include "editor/notes.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace tracker::app {

namespace {
constexpr int octaves = core::highest_note / 12;
constexpr std::array white_notes{0, 2, 4, 5, 7, 9, 11};
constexpr int white_keys = octaves * static_cast<int>(white_notes.size());
/// Semitone and the white key that it follows.
constexpr std::array<std::pair<int, int>, 5> black_notes{{{1, 0}, {3, 1}, {6, 3}, {8, 4}, {10, 5}}};

std::size_t place_of(std::int32_t size) {
    return static_cast<std::size_t>(std::clamp(size, 1, Settings::max_keyboard_size) - 1);
}

/// "C#5", without the dash of patterns.
std::string key_name(std::uint8_t note) {
    auto name = editor::note_name(note);
    std::erase(name, '-');
    return name;
}
} // namespace

float KeyboardView::height(std::int32_t size) {
    constexpr std::array<float, Settings::max_keyboard_size> lines{4, 6, 9, 13};
    return ImGui::GetFontSize() * lines.at(place_of(size));
}

std::int32_t KeyboardView::draw(Session& session, ImVec2 area, std::int32_t size) {
    if (area.x < 1 || area.y < 1) {
        return 0;
    }
    std::int32_t change = 0;
    auto origin = ImGui::GetCursorScreenPos();
    const auto end = origin;
    const float button = ImGui::GetFrameHeight();
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true); // Shortcuts do the same.
    if (area.x > button * 10) {
        area.x -= button;
        const float x = end.x + area.x;
        ImGui::SetCursorScreenPos({x, origin.y});
        if (icon_button("keyboard menu", Icon::menu)) {
            session.menu_request = Panel::keyboard;
        }
        ImGui::SetItemTooltip("Menu of the keyboard");
        // The others need a second and a third line.
        if (area.y >= button * 2) {
            ImGui::SetCursorScreenPos({x, origin.y + button});
            ImGui::BeginDisabled(size >= Settings::max_keyboard_size);
            change += icon_button("larger keyboard", Icon::larger) ? 1 : 0;
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("Larger keyboard");
        }
        if (area.y >= button * 3) {
            ImGui::SetCursorScreenPos({x, origin.y + button * 2});
            ImGui::BeginDisabled(size <= 1);
            change -= icon_button("smaller keyboard", Icon::smaller) ? 1 : 0;
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("Smaller keyboard");
        }
        if (size > 1) {
            ImGui::SetCursorScreenPos(origin);
            if (icon_button("brush", Icon::larger)) {
                session.menu_request = Panel::keyboard;
                session.menu_position = ImVec2{origin.x, origin.y + button};
            }
            ImGui::SetItemTooltip("Play, paste, open and save the brush");
            origin.x += button;
            area.x -= button;
        }
    }
    ImGui::PopItemFlag();
    ImGui::SetCursorScreenPos(origin);
    draw_keys(session, area, size);
    return change;
}

void KeyboardView::draw_keys(Session& session, ImVec2 area, std::int32_t size) {
    constexpr std::array<float, Settings::max_keyboard_size> widths{0.0F, 1.2F, 2.0F, 3.0F};
    const auto& theme = session.theme;
    const auto origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("keyboard", area);
    const bool active = ImGui::IsItemActive();
    const bool clicked = ImGui::IsItemActivated();
    const auto mouse = ImGui::GetIO().MousePos;
    const float white_width = std::max(area.x / static_cast<float>(white_keys),
                                       ImGui::GetFontSize() * widths.at(place_of(size)));
    const float shown = area.x / white_width;
    const float last = std::max(static_cast<float>(white_keys) - shown, 0.0F);
    if (!active) { // Or the keys would move under the mouse.
        if (ImGui::IsItemHovered()) {
            scroll_ -= ImGui::GetIO().MouseWheel * 3;
        }
        if (octave_ != session.octave || shown_ != shown) {
            // Both rows of keys, if they fit, and the lower one otherwise.
            octave_ = session.octave;
            shown_ = shown;
            const auto from = static_cast<float>(octave_ * 7);
            scroll_ = std::min(std::max(scroll_, from + 20 - shown), from);
        }
        scroll_ = std::clamp(scroll_, 0.0F, last);
    }

    const float left = origin.x - scroll_ * white_width;
    const float black_width = white_width * 0.6F;
    const float black_height = area.y * 0.6F;
    const float text_height = ImGui::GetTextLineHeight();
    const ImVec2 end{origin.x + area.x, origin.y + area.y};
    const bool inside =
        mouse.x >= origin.x && mouse.x < end.x && mouse.y >= origin.y && mouse.y < end.y;
    auto& list = *ImGui::GetWindowDrawList();
    list.PushClipRect(origin, end, true);
    list.AddRectFilled(origin, end, theme.grid); // Seen between the white keys.
    std::uint8_t under_mouse = 0;
    const auto key = [&](int semitone, float x, float width, float height, ImU32 color,
                         ImU32 text_color) {
        if (x + width < origin.x || x > end.x) {
            return;
        }
        const auto note = static_cast<std::uint8_t>(semitone + 1);
        const bool sounds = session.sounds(note);
        const bool in_brush = session.brush.has_note(note);
        color = sounds ? theme.cursor : in_brush ? theme.brush_key : color;
        list.AddRectFilled({x, origin.y}, {x + width, origin.y + height}, color, 2);
        const auto name = key_name(note);
        const float name_width = ImGui::CalcTextSize(name.c_str()).x;
        // Those of the C are always there, because they have room above the next keys.
        if (semitone % 12 == 0 || name_width <= width - 2) {
            list.AddText(
                {x + std::max((width - name_width) / 2, 1.0F), origin.y + height - text_height},
                sounds || in_brush ? theme.background : text_color, name.c_str());
        }
        if (inside && mouse.x >= x && mouse.x < x + width && mouse.y < origin.y + height) {
            under_mouse = note; // Black keys come later and win.
        }
    };
    for (int i = 0; i < white_keys; ++i) {
        const auto in_octave = static_cast<std::size_t>(i % 7);
        key(i / 7 * 12 + white_notes.at(in_octave), left + static_cast<float>(i) * white_width,
            white_width - 1, area.y, theme.white_key, theme.key_text);
    }
    for (int octave = 0; octave < octaves; ++octave) {
        for (const auto& [semitone, after] : black_notes) {
            const float x =
                left + static_cast<float>(octave * 7 + after + 1) * white_width - black_width / 2;
            key(octave * 12 + semitone, x, black_width, black_height, theme.black_key, theme.dim);
        }
    }
    list.PopClipRect();
    const std::uint8_t wanted = active ? under_mouse : std::uint8_t{0};
    if (wanted != pressed_) {
        session.release(pressed_);
        pressed_ = wanted;
        if (wanted != 0) {
            session.press(wanted);
            if (clicked) { // Sliding over the keys only plays them.
                session.write_note(wanted);
            }
        }
    }
}

} // namespace tracker::app
