#include "app/views.h"
#include "app/widgets.h"
#include "editor/notes.h"
#include "editor/recording.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace tracker::app {

namespace {

constexpr const char* window = "Touch Theremin";
constexpr std::int32_t semitone = 256;
constexpr std::int32_t octave_size = 12 * semitone;
constexpr std::int32_t octaves = core::highest_note / 12;
/// The highest pitch, which is that of the last key.
constexpr std::int32_t highest_pitch = (core::highest_note - 1) * semitone;

} // namespace

void ThereminView::draw(Session& session) {
    if (session.show_theremin && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) {
        session.show_theremin = false;
        const auto lowest = session.octave * octave_size;
        if (pitch_ < lowest || pitch_ > lowest + octaves_ * octave_size) {
            pitch_ = std::min(lowest + octave_size, highest_pitch);
        }
        ImGui::OpenPopup(window);
    }
    if (!begin_dialog(window)) {
        if (std::exchange(by_mouse_, false) || std::exchange(by_key_, false)) {
            by_key_ = false;
            session.end_touch();
        }
        return;
    }
    const float unit = ImGui::GetFontSize();
    if (session.selected_module() == nullptr || session.module == 0) {
        ImGui::TextUnformatted("Select a module to play first.");
    } else {
        text(session.selected_module()->name);
    }
    ImGui::SetNextItemWidth(unit * 6);
    ImGui::InputInt("Lowest octave", &session.octave);
    session.octave = std::clamp(session.octave, 0, octaves - 1);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(unit * 6);
    ImGui::InputInt("Octaves", &octaves_);
    octaves_ = std::clamp(octaves_, 1, octaves);

    // The arrow keys belong to the field, so it's a window of its own.
    const auto screen = ImGui::GetIO().DisplaySize;
    const ImVec2 size{std::max(std::min(unit * 45, screen.x - unit * 4), unit),
                      std::max(std::min(unit * 18, screen.y - unit * 12), unit)};
    if (ImGui::IsWindowAppearing()) {
        ImGui::SetNextWindowFocus();
    }
    if (ImGui::BeginChild("field", size, ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar |
                              ImGuiWindowFlags_NoScrollWithMouse)) {
        draw_field(session, size);
    }
    ImGui::EndChild();
    ImGui::TextUnformatted("Right is higher and up is louder. Shift writes the pitch into the "
                           "pattern.\nArrow keys move the point, with Ctrl in small steps, and "
                           "Space plays it.\nPage Up and Page Down change the octave.");
    if (dialog_button("Close", 1, true) || cancelled()) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void ThereminView::draw_field(Session& session, ImVec2 size) {
    const auto& theme = session.theme;
    const auto& io = ImGui::GetIO();
    const auto origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("field", size);
    const bool active = ImGui::IsItemActive();
    const bool playable = session.module != 0;

    if (ImGui::IsWindowFocused()) {
        const auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, true); };
        const auto direction = [&](ImGuiKey less, ImGuiKey more) {
            return (pressed(more) ? 1 : 0) - (pressed(less) ? 1 : 0);
        };
        const int octave = direction(ImGuiKey_PageDown, ImGuiKey_PageUp);
        session.octave = std::clamp(session.octave + octave, 0, octaves - 1);
        pitch_ += octave * octave_size + direction(ImGuiKey_LeftArrow, ImGuiKey_RightArrow) *
                                             (io.KeyCtrl ? semitone / 16 : semitone);
        velocity_ += direction(ImGuiKey_DownArrow, ImGuiKey_UpArrow) * (io.KeyCtrl ? 2 : 16);
    }
    const auto lowest = session.octave * octave_size;
    const auto highest = std::min(lowest + octaves_ * octave_size, highest_pitch);
    if (active) {
        const auto part = [](float place, float length) {
            return std::clamp(place / length, 0.0F, 1.0F);
        };
        pitch_ =
            lowest + static_cast<std::int32_t>(std::lround(part(io.MousePos.x - origin.x, size.x) *
                                                           static_cast<float>(highest - lowest)));
        velocity_ = static_cast<std::int32_t>(
            std::lround((1 - part(io.MousePos.y - origin.y, size.y)) * modules::max_velocity));
    }
    pitch_ = std::clamp(pitch_, lowest, highest);
    velocity_ = std::clamp(velocity_, 0, modules::max_velocity);

    const bool space = by_key_
                           ? ImGui::IsKeyDown(ImGuiKey_Space)
                           : ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Space, false);
    const bool was_playing = by_mouse_ || by_key_;
    by_mouse_ = active && playable;
    by_key_ = space && playable;
    if (by_mouse_ || by_key_) {
        session.touch(pitch_, velocity_);
        if (!was_playing && io.KeyShift) {
            session.write_pitch(static_cast<std::uint16_t>(modules::pitch_base - pitch_),
                                editor::pattern_velocity(velocity_));
        }
    } else if (was_playing) {
        session.end_touch();
    }

    auto& list = *ImGui::GetWindowDrawList();
    const ImVec2 end{origin.x + size.x, origin.y + size.y};
    list.AddRectFilled(origin, end, theme.background);
    const auto place_of = [&](std::int32_t pitch) {
        return origin.x + size.x * static_cast<float>(pitch - lowest) /
                              static_cast<float>(std::max(highest - lowest, 1));
    };
    const float gap = place_of(lowest + semitone) - origin.x;
    for (std::int32_t pitch = lowest; pitch <= highest; pitch += semitone) {
        const bool first = pitch % octave_size == 0;
        const float x = place_of(pitch);
        if (!first && gap < 4) {
            continue;
        }
        list.AddLine({x, origin.y}, {x, end.y}, first ? theme.dim : theme.grid);
        if (first) {
            const auto name = editor::note_name(static_cast<std::uint8_t>(pitch / semitone + 1));
            draw_text(list, {x + 3, origin.y + 2}, theme.text, name, end.x - x - 3);
        }
    }
    const ImVec2 point{place_of(pitch_),
                       end.y - size.y * static_cast<float>(velocity_) / modules::max_velocity};
    const bool plays = session.touching();
    list.AddLine({origin.x, point.y}, {end.x, point.y}, theme.grid);
    list.AddCircleFilled(point, ImGui::GetFontSize() / 2, plays ? theme.cursor : theme.dim);
}

} // namespace tracker::app
