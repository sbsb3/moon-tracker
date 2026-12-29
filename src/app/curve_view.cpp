#include "app/views.h"
#include "app/widgets.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string>
#include <utility>

namespace tracker::app {

namespace {

using Unit = editor::CurveInfo::Unit;

constexpr std::array<const char*, 12> note_names{"C",  "C#", "D",  "D#", "E",  "F",
                                                 "F#", "G",  "G#", "A",  "A#", "B"};

std::string merge_key(std::size_t slot, const editor::CurveInfo& info) {
    return std::format("curve:{}:{}", slot, info.block);
}

} // namespace

bool ModuleView::draw_curve(Session& session, const editor::CurveInfo& info,
                            editor::CurveValues& values) {
    const auto& theme = session.theme;
    const auto origin = ImGui::GetCursorScreenPos();
    const ImVec2 area{std::max(ImGui::GetContentRegionAvail().x, 32.0F), ImGui::GetFontSize() * 8};
    const ImVec2 end{origin.x + area.x, origin.y + area.y};
    const auto count = static_cast<float>(values.size());
    const auto range = static_cast<float>(info.max - info.min);

    // The keyboard has the two bars below.
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::InvisibleButton("curve", area);
    ImGui::PopItemFlag();
    const auto mouse = ImGui::GetIO().MousePos;
    const auto point_at = [&](float x) {
        const auto place = std::clamp((x - origin.x) / area.x, 0.0F, 1.0F) * count;
        return std::min(static_cast<std::size_t>(place), values.size() - 1);
    };
    bool changed = false;
    if (ImGui::IsItemActive()) {
        const auto point = point_at(mouse.x);
        const auto level = std::clamp((end.y - mouse.y) / area.y, 0.0F, 1.0F) * range;
        const auto value = info.min + static_cast<std::int32_t>(
                                          std::lround(level / static_cast<float>(info.step))) *
                                          info.step;
        const std::pair now{point, value};
        // From where the mouse was, so that a fast movement leaves no gaps.
        if (stroke_ != now) {
            const auto from = stroke_.value_or(now);
            changed = editor::draw_line(values, info, from.first, from.second, point, value);
            stroke_ = now;
        }
        point_ = static_cast<std::int32_t>(point);
    } else {
        stroke_.reset();
    }
    if (ImGui::IsItemDeactivated()) {
        session.document().history().end_merge();
    }
    if (ImGui::IsItemHovered() && !ImGui::IsItemActive()) {
        const auto point = point_at(mouse.x);
        ImGui::SetTooltip("%s: %s",
                          editor::curve_text(info.input, static_cast<std::int32_t>(point)).c_str(),
                          editor::curve_text(info.output, values[point]).c_str());
    }

    auto& list = *ImGui::GetWindowDrawList();
    const auto left_of = [&](std::size_t point) {
        return origin.x + area.x * static_cast<float>(point) / count;
    };
    const auto y_of = [&](std::int32_t value) {
        const auto level = static_cast<float>(value - info.min) / range;
        return end.y - std::clamp(level, 0.0F, 1.0F) * area.y;
    };
    list.PushClipRect(origin, end, true);
    list.AddRectFilled(origin, end, theme.background);
    // Lines at every octave, or else at the quarters.
    const std::size_t distance =
        info.input == Unit::note ? 12 : std::max<std::size_t>(values.size() / 4, 1);
    for (auto point = distance; point < values.size(); point += distance) {
        list.AddLine({left_of(point), origin.y}, {left_of(point), end.y}, theme.grid);
    }
    for (int quarter = 1; quarter < 4; ++quarter) {
        const float y = origin.y + area.y * static_cast<float>(quarter) / 4;
        list.AddLine({origin.x, y}, {end.x, y}, theme.grid);
    }
    const auto selected = static_cast<std::size_t>(point_);
    const auto first = line_from_ ? std::min(*line_from_, selected) : selected;
    const auto last = line_from_ ? std::max(*line_from_, selected) : selected;
    list.AddRectFilled({left_of(first), origin.y},
                       {std::max(left_of(last + 1), left_of(first) + 1), end.y}, theme.selection);
    if (info.wave) {
        const float middle = y_of(0);
        for (std::size_t i = 0; i < values.size(); ++i) {
            const float y = y_of(values[i]);
            list.AddRectFilled({left_of(i), std::min(y, middle) - 0.5F},
                               {left_of(i + 1) - 1, std::max(y, middle) + 0.5F}, theme.module);
        }
    } else {
        const float half = area.x / count / 2;
        for (std::size_t i = 0; i + 1 < values.size(); ++i) {
            list.AddLine({left_of(i) + half, y_of(values[i])},
                         {left_of(i + 1) + half, y_of(values[i + 1])}, theme.module, 2.0F);
        }
    }
    const float middle = (left_of(selected) + left_of(selected + 1)) / 2;
    list.AddCircleFilled({middle, y_of(values[selected])}, ImGui::GetFontSize() / 4, theme.cursor);
    list.PopClipRect();
    return changed;
}

void ModuleView::draw_curves(Session& session, const core::Module& module) {
    const auto curves = editor::curves_of(module.type);
    if (curves.empty()) {
        return;
    }
    const auto slot = session.module;
    if (curve_module_ != slot || curve_song_ != session.songs) {
        curve_module_ = slot;
        curve_song_ = session.songs;
        line_from_.reset();
        stroke_.reset();
    }
    ImGui::PushID("curves");
    ImGui::SeparatorText(curves.size() == 1 ? curves.front().name : "Curves");
    curve_ = std::clamp(curve_, 0, static_cast<std::int32_t>(curves.size()) - 1);
    if (curves.size() > 1) {
        std::vector<std::string> names;
        for (const auto& curve : curves) {
            names.emplace_back(curve.name);
        }
        ImGui::SetNextItemWidth(-1);
        if (choose("##which", curve_, names)) {
            line_from_.reset();
        }
    }
    const auto& info = curves[static_cast<std::size_t>(curve_)];
    const auto last = static_cast<std::int32_t>(info.points) - 1;
    point_ = std::clamp(point_, 0, last);
    if (line_from_ && *line_from_ >= info.points) {
        line_from_.reset(); // Another type of module took the slot.
    }

    auto values = editor::read_curve(module, info);
    bool changed = draw_curve(session, info, values);
    bool merge = true; // For what is dragged.

    // The same by keyboard: a point, its value, and lines between two points.
    const auto& colors = session.theme.controller_groups;
    ImGui::PushID("point");
    draw_bar(session,
             {.name = "Point",
              .value = editor::curve_text(info.input, point_),
              .max = last,
              .color = colors[0]},
             point_);
    ImGui::PopID();
    const auto point = static_cast<std::size_t>(point_);
    ImGui::PushID("value");
    auto value = std::clamp(values[point], info.min, info.max);
    if (draw_bar(session,
                 {.name = "Value",
                  .value = editor::curve_text(info.output, values[point]),
                  .min = info.min,
                  .max = info.max,
                  .color = colors[1]},
                 value)
            .changed) {
        values[point] = value;
        changed = true;
    }
    ImGui::PopID();

    const float unit = ImGui::GetFontSize();
    if (!line_from_) {
        if (ImGui::Button("Begin a line")) {
            line_from_ = point;
        }
        ImGui::SetItemTooltip("Then choose another point and its value");
    } else if (ImGui::Button("End the line")) {
        const auto from = std::exchange(line_from_, std::nullopt).value();
        changed |= editor::draw_line(values, info, from, values[from], point, values[point]);
        merge = false;
    }
    using editor::CurveEdit;
    for (const auto& [label, edit] :
         {std::pair{"Smooth", CurveEdit::smooth}, std::pair{"Upside down", CurveEdit::upside_down},
          std::pair{"Back to front", CurveEdit::back_to_front}}) {
        same_line_if(unit * 7);
        if (ImGui::Button(label)) {
            editor::edit_curve(values, info, edit);
            changed = true;
            merge = false;
        }
    }
    same_line_if(unit * 7);
    if (ImGui::Button("Reset")) {
        values = editor::original_curve(info);
        changed = true;
        merge = false;
    }

    if (info.output == Unit::pitch) {
        ImGui::TextUnformatted("Lead every note to the nearest of:");
        const auto scale = editor::scale_of_curve(info, values);
        for (std::size_t i = 0; i < note_names.size(); ++i) {
            const auto bit = 1U << i;
            bool on = (scale & bit) != 0;
            if (i > 0) {
                same_line_if(unit * 3.5F);
            }
            // The last one stays, since a scale needs a note.
            if (ImGui::Checkbox(note_names[i], &on) && (scale ^ bit) != 0) {
                values = editor::curve_of_scale(info, scale ^ bit);
                changed = true;
                merge = false;
            }
        }
    }
    ImGui::PopID();

    if (changed) {
        if (!merge) {
            session.document().history().end_merge();
        }
        session.edit(
            "Change a curve",
            [&](core::Project& next) {
                return editor::write_curve(*next.modules[slot], info, values);
            },
            merge ? merge_key(slot, info) : std::string());
    }
}

} // namespace tracker::app
