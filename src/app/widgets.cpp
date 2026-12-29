#include "app/widgets.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>

namespace tracker::app {

void text(const std::string& value) {
    ImGui::TextUnformatted(value.data(), value.data() + value.size());
}

bool edit_number(const char* label, std::int32_t& value, std::int32_t min, std::int32_t max,
                 float width) {
    ImGui::PushID(label);
    auto* const storage = ImGui::GetStateStorage();
    int* const active = storage->GetIntRef(ImGui::GetID("active"), 0);
    // Another reference would invalidate the first one, so read the flag now.
    const bool was_active = *active != 0;
    const auto number_id = ImGui::GetID("number");
    int number = was_active ? storage->GetInt(number_id, value) : value;
    ImGui::SetNextItemWidth(width);
    ImGui::InputInt(label, &number, 1, 10);
    const bool finished = ImGui::IsItemDeactivatedAfterEdit();
    storage->SetInt(number_id, number);
    storage->SetInt(ImGui::GetID("active"), ImGui::IsItemActive() ? 1 : 0);
    ImGui::PopID();
    if (!finished) {
        return false;
    }
    const auto result = std::clamp(number, min, max);
    const bool changed = result != value;
    value = result;
    return changed;
}

bool edit_channel(const char* label, std::uint8_t& channel) {
    const auto name = [](int number) {
        return number == core::MidiNotes::any_channel ? std::string("All channels")
                                                      : std::format("Channel {}", number);
    };
    const auto before = channel;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
    if (ImGui::BeginCombo(label, name(channel).c_str())) {
        for (int i = 0; i <= core::MidiNotes::channels; ++i) {
            if (ImGui::Selectable(name(i).c_str(), i == channel)) {
                channel = static_cast<std::uint8_t>(i);
            }
        }
        ImGui::EndCombo();
    }
    return channel != before;
}

bool edit_text(const char* label, std::string& value, float width) {
    std::array<char, 512> buffer{};
    value.copy(buffer.data(), buffer.size() - 1);
    ImGui::SetNextItemWidth(width);
    if (!ImGui::InputText(label, buffer.data(), buffer.size())) {
        return false;
    }
    value = buffer.data();
    return true;
}

bool edit_color(const char* label, core::Color& color) {
    constexpr float most = 255.0F;
    std::array<float, 3> parts{static_cast<float>(color.red) / most,
                               static_cast<float>(color.green) / most,
                               static_cast<float>(color.blue) / most};
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
    if (!ImGui::ColorEdit3(label, parts.data())) {
        return false;
    }
    const auto byte = [](float part) {
        return static_cast<std::uint8_t>(std::lround(std::clamp(part, 0.0F, 1.0F) * most));
    };
    color = {byte(parts[0]), byte(parts[1]), byte(parts[2])};
    return true;
}

bool edit_color(const char* label, PackedColor& color, bool translucent) {
    auto parts = ImGui::ColorConvertU32ToFloat4(color);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16);
    const bool changed =
        translucent ? ImGui::ColorEdit4(label, &parts.x, ImGuiColorEditFlags_AlphaPreviewHalf)
                    : ImGui::ColorEdit3(label, &parts.x);
    if (changed) {
        color = ImGui::ColorConvertFloat4ToU32(parts);
    }
    return changed;
}

bool choose(const char* label, std::int32_t& value, std::span<const std::string> names,
            bool show_value) {
    const auto current = static_cast<std::size_t>(value);
    bool changed = false;
    const char* const shown = current < names.size() ? names[current].c_str() : "?";
    if (ImGui::BeginCombo(label, show_value ? shown : "",
                          show_value ? ImGuiComboFlags_None : ImGuiComboFlags_NoArrowButton)) {
        for (std::size_t i = 0; i < names.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(names[i].c_str(), i == current) && i != current) {
                value = static_cast<std::int32_t>(i);
                changed = true;
            }
            if (i == current) {
                ImGui::SetItemDefaultFocus();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    return changed;
}

std::vector<std::string> value_names(const modules::ControllerInfo& info) {
    const std::string_view separator = info.unit.find(", ") == std::string_view::npos ? "/" : ", ";
    std::vector<std::string> names;
    for (std::size_t from = 0; from != std::string_view::npos;) {
        const auto to = info.unit.find(separator, from);
        names.emplace_back(info.unit.substr(from, to == std::string_view::npos ? to : to - from));
        from = to == std::string_view::npos ? to : to + separator.size();
    }
    if (info.scaling != modules::Scaling::numeric || names.size() < 2 ||
        static_cast<std::int64_t>(names.size()) != std::int64_t{info.max} - info.min + 1) {
        names.clear();
    }
    return names;
}

bool text_button(const char* id, const std::string& value, float width) {
    const auto position = ImGui::GetCursorScreenPos();
    ImGui::PushID(id);
    const bool pressed = ImGui::Button("##text", {width, ImGui::GetFrameHeight()});
    ImGui::PopID();
    const auto padding = ImGui::GetStyle().FramePadding;
    draw_text(*ImGui::GetWindowDrawList(), {position.x + padding.x, position.y + padding.y},
              ImGui::GetColorU32(ImGuiCol_Text), value, width - padding.x);
    return pressed;
}

float text_button_width(const std::string& value) {
    return std::ceil(ImGui::CalcTextSize(value.data(), value.data() + value.size()).x) +
           ImGui::GetStyle().FramePadding.x * 2;
}

float meter_length(float peak) {
    constexpr float range = 60.0F; // In dB.
    return peak > 0 ? std::clamp(1 + 20 * std::log10(peak) / range, 0.0F, 1.0F) : 0.0F;
}

void same_line_if(float width) {
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < width) {
        ImGui::NewLine();
    }
}

bool fits(float width) {
    ImGui::SameLine();
    return ImGui::GetContentRegionAvail().x >= width;
}

void end_row() {
    ImGui::SameLine();
    ImGui::NewLine();
}

void draw_text(ImDrawList& list, ImVec2 position, ImU32 color, const std::string& value,
               float width) {
    const ImVec4 clip(position.x, position.y, position.x + std::max(width, 0.0F),
                      position.y + ImGui::GetTextLineHeight());
    list.AddText(ImGui::GetFont(), ImGui::GetFontSize(), position, color, value.data(),
                 value.data() + value.size(), 0.0F, &clip);
}

ImU32 text_on(const Theme& theme, ImU32 color) {
    const auto brightness = [](ImU32 of) {
        const auto parts = ImGui::ColorConvertU32ToFloat4(of);
        return 0.3F * parts.x + 0.6F * parts.y + 0.1F * parts.z;
    };
    const float place = brightness(color);
    return std::fabs(brightness(theme.text) - place) >
                   std::fabs(brightness(theme.background) - place)
               ? theme.text
               : theme.background;
}

ImU32 with_alpha(ImU32 color, float alpha) {
    auto parts = ImGui::ColorConvertU32ToFloat4(color);
    parts.w *= alpha;
    return ImGui::ColorConvertFloat4ToU32(parts);
}

bool begin_dialog(const char* name) {
    const auto center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, {0.5F, 0.5F});
    if (!ImGui::BeginPopupModal(name, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return false;
    }
    if (ImGui::IsWindowAppearing()) {
        ImGui::SetNavCursorVisible(true); // Or Enter wouldn't press the default button.
    }
    return true;
}

bool cancelled() {
    return ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsWindowAppearing();
}

bool dialog_button(const char* label, int number, bool last) {
    const auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, false); };
    const bool clicked = ImGui::Button(label);
    if (ImGui::GetIO().WantTextInput || ImGui::GetIO().KeyMods != ImGuiMod_None ||
        ImGui::IsWindowAppearing()) {
        return clicked;
    }
    return clicked || pressed(static_cast<ImGuiKey>(ImGuiKey_0 + number)) ||
           pressed(static_cast<ImGuiKey>(ImGuiKey_Keypad0 + number)) ||
           (number == 1 && pressed(ImGuiKey_Y)) || (last && pressed(ImGuiKey_N));
}

} // namespace tracker::app
