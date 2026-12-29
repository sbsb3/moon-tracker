#include "app/views.h"
#include "app/widgets.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string>

namespace tracker::app {

namespace {

using ShapeNames = std::array<std::string, modules::SpectraVoice::shape_count>;

const ShapeNames& shape_names() {
    static const ShapeNames names{"half sine",
                                  "square",
                                  "organ 1",
                                  "organ 2",
                                  "organ 3",
                                  "organ 4",
                                  "sine",
                                  "random",
                                  "triangle 1",
                                  "triangle 2",
                                  "overtones 1",
                                  "overtones 2",
                                  "overtones 3",
                                  "overtones 4",
                                  "wide overtones 1",
                                  "wide overtones 2",
                                  "wide overtones 3",
                                  "wide overtones 4",
                                  "metal"};
    return names;
}

} // namespace

bool ModuleView::draw_spectrum(Session& session, editor::Harmonics& harmonics) {
    const auto& theme = session.theme;
    const float unit = ImGui::GetFontSize();
    const auto origin = ImGui::GetCursorScreenPos();
    const ImVec2 area{std::max(ImGui::GetContentRegionAvail().x, 32.0F), unit * 8};
    const ImVec2 end{origin.x + area.x, origin.y + area.y};
    // Points at the edges can be seen whole.
    const float margin = unit * 0.4F;
    const ImVec2 inside{area.x - 2 * margin, area.y - 2 * margin};
    constexpr auto top = static_cast<float>(editor::max_harmonic_level);
    const auto x_of = [&](double frequency) {
        return origin.x + margin +
               static_cast<float>(editor::place_of_frequency(frequency)) * inside.x;
    };
    const auto y_of = [&](std::int32_t level) {
        return end.y - margin - static_cast<float>(level) / top * inside.y;
    };
    const auto place_of = [&](const editor::Harmonic& harmonic) {
        return ImVec2{x_of(harmonic.frequency), y_of(harmonic.volume)};
    };
    const auto frequency_at = [&](float x) {
        return editor::frequency_at_place(static_cast<double>((x - origin.x - margin) / inside.x));
    };
    const auto level_at = [&](float y) {
        const float level = std::clamp((end.y - margin - y) / inside.y, 0.0F, 1.0F);
        return static_cast<std::int32_t>(std::lround(level * top));
    };
    // Silent harmonics are left out, but the selected one can always be pulled up again.
    const auto shown = [&](std::size_t number) {
        return harmonics[number].volume > 0 || number == static_cast<std::size_t>(harmonic_);
    };

    // The keyboard has the table below.
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::InvisibleButton("spectrum", area);
    ImGui::PopItemFlag();
    const auto mouse = ImGui::GetIO().MousePos;
    std::optional<std::size_t> hit; // The nearest one, if it is under the mouse.
    float nearest = unit * unit * 0.5F;
    for (std::size_t i = 0; i < harmonics.size(); ++i) {
        const auto place = place_of(harmonics[i]);
        const float x = place.x - mouse.x;
        const float y = place.y - mouse.y;
        if (shown(i) && x * x + y * y < nearest) {
            nearest = x * x + y * y;
            hit = i;
        }
    }
    bool other_harmonics = false;
    if (ImGui::IsItemActivated()) {
        const bool twice = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        widening_ = ImGui::GetIO().KeyShift;
        if (hit) {
            harmonic_ = static_cast<std::int32_t>(*hit);
            auto& harmonic = harmonics[*hit];
            if (twice && harmonic.volume > 0) {
                harmonic.volume = 0;
                other_harmonics = true;
            } else {
                const auto place = place_of(harmonic);
                grab_ = ImVec2{mouse.x - place.x, mouse.y - place.y};
            }
        } else if (twice) {
            if (const auto added =
                    editor::add_harmonic(harmonics, frequency_at(mouse.x), level_at(mouse.y),
                                         static_cast<std::size_t>(harmonic_))) {
                harmonic_ = static_cast<std::int32_t>(*added);
                widening_ = false;
                grab_ = ImVec2{};
                other_harmonics = true;
            } else {
                session.message = "All harmonics are in use";
            }
        }
    } else if (ImGui::IsItemActive() && grab_) {
        auto& harmonic = harmonics[static_cast<std::size_t>(harmonic_)];
        const auto frequency = frequency_at(mouse.x - grab_->x);
        if (widening_) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                harmonic.width = editor::width_reaching(harmonic, frequency);
            }
        } else {
            // One below the picture's range stays there until it is moved sideways.
            if (frequency != frequency_at(x_of(harmonic.frequency))) {
                harmonic.frequency = frequency;
            }
            harmonic.volume = level_at(mouse.y - grab_->y);
        }
    } else if (!ImGui::IsItemActive()) {
        grab_.reset();
    }
    if (ImGui::IsItemDeactivated()) {
        session.document().history().end_merge();
    }
    if (ImGui::IsItemHovered() && !ImGui::IsItemActive()) {
        if (hit) {
            const auto& harmonic = harmonics[*hit];
            ImGui::SetTooltip("Harmonic %d: %d Hz, volume %d, width %d\nDrag to move it, or with "
                              "Shift to change its width.\nDouble-click to remove it.",
                              static_cast<int>(*hit) + 1, harmonic.frequency, harmonic.volume,
                              harmonic.width);
        } else {
            ImGui::SetTooltip("%d Hz\nDouble-click to add a harmonic.", frequency_at(mouse.x));
        }
    }
    if (!ImGui::IsItemVisible()) {
        return other_harmonics;
    }

    auto& list = *ImGui::GetWindowDrawList();
    list.PushClipRect(origin, end, true);
    list.AddRectFilled(origin, end, theme.background);
    for (int quarter = 0; quarter <= 4; ++quarter) {
        const float y = y_of(quarter * editor::max_harmonic_level / 4);
        list.AddLine({origin.x, y}, {end.x, y}, theme.grid);
    }
    for (const auto& [frequency, label] :
         {std::pair{100, "100 Hz"}, std::pair{1000, "1 kHz"}, std::pair{10000, "10 kHz"}}) {
        const float x = x_of(frequency);
        list.AddLine({x, origin.y}, {x, end.y}, theme.grid);
        draw_text(list, {x + unit * 0.2F, origin.y}, theme.dim, label, end.x - x);
    }
    const auto selected = static_cast<std::size_t>(harmonic_);
    const auto fill = [&](std::span<const editor::Harmonic> part, ImU32 color) {
        const auto levels =
            editor::draw_spectrum(part, static_cast<std::size_t>(std::max(inside.x, 1.0F)));
        for (std::size_t i = 0; i < levels.size(); ++i) {
            if (levels[i] > 0) {
                const float x = origin.x + margin + static_cast<float>(i);
                list.AddRectFilled({x, y_of(levels[i])}, {x + 1, y_of(0)}, color);
            }
        }
    };
    fill(harmonics, theme.module);
    auto alone = harmonics; // In its place, which decides about the lines of metal.
    for (std::size_t i = 0; i < alone.size(); ++i) {
        alone[i].volume = i == selected ? alone[i].volume : 0;
    }
    fill(alone, theme.selection);
    for (std::size_t i = 0; i < harmonics.size(); ++i) {
        if (shown(i)) {
            const auto place = place_of(harmonics[i]);
            list.AddCircleFilled(place, unit * (i == selected ? 0.35F : 0.25F),
                                 i == selected ? theme.cursor : theme.text);
        }
    }
    list.PopClipRect();
    return other_harmonics;
}

void ModuleView::draw_harmonics(Session& session, const core::Module& module) {
    ImGui::SeparatorText("Harmonics");
    const auto before = editor::read_harmonics(module);
    auto harmonics = before;
    const bool merge = !draw_spectrum(session, harmonics);

    // The same by keyboard.
    if (ImGui::BeginTable("harmonics", 5, ImGuiTableFlags_SizingStretchSame)) {
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Frequency");
        ImGui::TableSetupColumn("Volume");
        ImGui::TableSetupColumn("Width");
        ImGui::TableSetupColumn("Shape");
        ImGui::TableHeadersRow();
        for (std::size_t i = 0; i < harmonics.size(); ++i) {
            auto& harmonic = harmonics[i];
            // Going to a field selects its harmonic. If the focus stays there, the mouse can still
            // select another one in the picture.
            const auto select = [&] {
                if (ImGui::IsItemActivated() ||
                    (ImGui::IsItemFocused() && harmonic_field_ != ImGui::GetItemID())) {
                    harmonic_ = static_cast<std::int32_t>(i);
                    harmonic_field_ = ImGui::GetItemID();
                }
            };
            const auto slider = [&](const char* id, std::int32_t& value, std::int32_t max,
                                    const char* format, ImGuiSliderFlags flags) {
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth(-1);
                ImGui::SliderInt(id, &value, 0, max, format, flags | ImGuiSliderFlags_AlwaysClamp);
                select();
                if (ImGui::IsItemDeactivated()) {
                    session.document().history().end_merge();
                }
            };
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            if (i == static_cast<std::size_t>(harmonic_)) {
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, session.theme.selection);
            }
            ImGui::TableNextColumn();
            text(std::format("{}", i + 1));
            slider("##frequency", harmonic.frequency, editor::max_harmonic_frequency, "%d Hz",
                   ImGuiSliderFlags_Logarithmic);
            slider("##volume", harmonic.volume, editor::max_harmonic_level, "%d",
                   ImGuiSliderFlags_None);
            slider("##width", harmonic.width, editor::max_harmonic_level, "%d",
                   ImGuiSliderFlags_None);
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-1);
            choose("##shape", harmonic.shape, shape_names());
            select();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (harmonics != before) {
        const auto slot = session.module;
        if (!merge) {
            session.document().history().end_merge();
        }
        session.edit(
            "Change the harmonics",
            [&](core::Project& next) { editor::write_harmonics(*next.modules[slot], harmonics); },
            merge ? std::format("harmonics:{}", slot) : std::string());
    }
}

} // namespace tracker::app
