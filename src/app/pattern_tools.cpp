#include "app/pattern_tools.h"

#include "app/widgets.h"
#include "editor/notes.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace tracker::app {

namespace {

using core::Field;

constexpr std::array fields{Field::note,       Field::velocity, Field::module,
                            Field::controller, Field::effect,   Field::value};
constexpr std::array windows{
    "",           "Interpolate",           "Transpose", "Shift lines", "Replace values",
    "Set effect", "Draw into the pattern",
};
static_assert(windows.size() == static_cast<std::size_t>(ToolWindow::count));

float field_width() { return ImGui::GetFontSize() * 9; }

void edit_int(const char* label, std::int32_t& value, std::int32_t min, std::int32_t max) {
    ImGui::SetNextItemWidth(field_width());
    ImGui::InputInt(label, &value);
    value = std::clamp(value, min, max);
}

void edit_hex(const char* label, std::uint32_t& value, std::uint32_t max, const char* format) {
    ImGui::SetNextItemWidth(field_width());
    ImGui::InputScalar(label, ImGuiDataType_U32, &value, nullptr, nullptr, format,
                       ImGuiInputTextFlags_CharsHexadecimal);
    value = std::min(value, max);
}

/// Velocities and modules are stored plus one.
std::uint32_t shown_offset(Field field) {
    return field == Field::velocity || field == Field::module ? 1 : 0;
}

/// A value of a column, as it is stored.
void edit_field(const char* label, Field field, std::uint32_t& value) {
    if (field == Field::note) {
        auto number = static_cast<int>(std::clamp<std::uint32_t>(value, 1, core::highest_note));
        ImGui::SetNextItemWidth(field_width());
        ImGui::SliderInt(label, &number, 1, core::highest_note,
                         editor::note_name(static_cast<std::uint8_t>(number)).c_str(),
                         ImGuiSliderFlags_NoInput);
        value = static_cast<std::uint32_t>(number);
        return;
    }
    const auto offset = shown_offset(field);
    auto shown = std::max(value, offset) - offset;
    const bool wide = field == Field::value || field == Field::module;
    edit_hex(label, shown, core::field_limit(field) - offset, wide ? "%04X" : "%02X");
    value = shown + offset;
}

} // namespace

const char* field_name(Field field) {
    constexpr std::array names{"NN", "VV", "MM", "CC", "EE", "XXYY"};
    return names.at(static_cast<std::size_t>(field));
}

const char* draw_tool_name(DrawTool tool) {
    constexpr std::array names{"Off",
                               "Brush",
                               "Note off",
                               "Levels of the velocity",
                               "Levels of the value",
                               "Erase a column",
                               "Erase whole cells",
                               "Play and copy to the brush"};
    static_assert(names.size() == static_cast<std::size_t>(DrawTool::count));
    return names.at(static_cast<std::size_t>(tool));
}

void choose_columns(core::Columns& columns) {
    constexpr std::array meanings{"Notes",       "Velocities", "Modules",
                                  "Controllers", "Effects",    "Values of controllers and effects"};
    for (std::size_t i = 0; i < fields.size(); ++i) {
        if (i > 0) {
            ImGui::SameLine();
        }
        bool chosen = columns.contains(fields[i]);
        if (ImGui::Checkbox(field_name(fields[i]), &chosen)) {
            columns.toggle(fields[i]);
        }
        ImGui::SetItemTooltip("%s", meanings[i]);
    }
}

void PatternTools::draw(Session& session) {
    if (session.tool_window != ToolWindow::none &&
        !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) {
        const auto window = std::exchange(session.tool_window, ToolWindow::none);
        message_.clear();
        if (const auto* pattern = session.pattern(); pattern && window == ToolWindow::replace) {
            const auto event = pattern->event_at(session.cursor.track, session.cursor.line);
            replaced_ = session.cursor.field;
            from_ = to_ = core::field_value(event, replaced_);
        }
        ImGui::OpenPopup(windows.at(static_cast<std::size_t>(window)));
    }
    using Draw = void (PatternTools::*)(Session&);
    constexpr std::array<std::pair<ToolWindow, Draw>, 6> contents{{
        {ToolWindow::transition, &PatternTools::draw_transition},
        {ToolWindow::transpose, &PatternTools::draw_transpose},
        {ToolWindow::shift, &PatternTools::draw_shift},
        {ToolWindow::replace, &PatternTools::draw_replace},
        {ToolWindow::effect, &PatternTools::draw_effect},
        {ToolWindow::draw, &PatternTools::draw_drawing},
    }};
    for (const auto& [window, draw_contents] : contents) {
        if (begin_dialog(windows.at(static_cast<std::size_t>(window)))) {
            (this->*draw_contents)(session);
            ImGui::EndPopup();
        }
    }
}

bool PatternTools::finish(const char* label) {
    if (!message_.empty()) {
        text(message_);
    }
    const bool used = dialog_button(label, 1, false);
    ImGui::SetItemDefaultFocus();
    ImGui::SameLine();
    if (dialog_button("Close", 2, true) || (cancelled() && !ImGui::IsAnyItemActive())) {
        ImGui::CloseCurrentPopup();
    }
    return used;
}

template <typename Change>
void PatternTools::apply(Session& session, const char* name, const char* problem, Change change) {
    const auto block = session.block();
    bool possible = false;
    const bool changed = session.edit(name, [&](core::Project& next) {
        auto* const pattern = core::pattern_for_slot(next, session.pattern_slot);
        possible = pattern != nullptr && change(*pattern, block);
        return possible;
    });
    message_ = changed ? "Done" : possible ? "Nothing has changed" : problem;
}

void PatternTools::draw_transition(Session& session) {
    constexpr std::array curves{"Straight", "Slow at the start", "Slow at the end",
                                "Slow at both ends"};
    static_assert(curves.size() == static_cast<std::size_t>(core::Curve::count));
    auto curve = static_cast<int>(transition_.curve);
    ImGui::SetNextItemWidth(field_width());
    if (ImGui::Combo("Curve", &curve, curves.data(), static_cast<int>(curves.size()))) {
        transition_.curve = static_cast<core::Curve>(curve);
    }
    ImGui::Checkbox("There and back", &transition_.ping_pong);
    auto step = static_cast<std::int32_t>(transition_.step);
    edit_int("Lines per step", step, 1, 256);
    transition_.step = static_cast<std::uint32_t>(step);
    auto repeats = static_cast<std::int32_t>(transition_.repeats);
    edit_int("Repeats", repeats, 1, 256);
    transition_.repeats = static_cast<std::uint32_t>(repeats);
    edit_int("Noise in percent", noise_, 0, 100);
    transition_.noise = noise_ / 100.0;
    choose_columns(transition_columns_);
    ImGui::SeparatorText("Envelope, in percent");
    edit_int("Start", envelope_start_, 0, 1000);
    edit_int("End", envelope_end_, 0, 1000);
    if (!message_.empty()) {
        text(message_);
    }
    const bool fill = dialog_button("Interpolate", 1, false);
    ImGui::SetItemDefaultFocus();
    ImGui::SetItemTooltip("Fills the lines between the first and the last one of the selection");
    ImGui::SameLine();
    const bool envelope = dialog_button("Apply the envelope", 2, false);
    ImGui::SetItemTooltip("Multiplies the velocities and values that are there");
    ImGui::SameLine();
    if (dialog_button("Close", 3, true) || (cancelled() && !ImGui::IsAnyItemActive())) {
        ImGui::CloseCurrentPopup();
    }
    if (fill || envelope) {
        ++transition_.seed; // Other noise every time.
    }
    if (fill) {
        apply(session, "Interpolate",
              "The first and last line need something in these columns, with the same controller",
              [&](core::Pattern& pattern, const core::Block& block) {
                  return core::interpolate(pattern, block, transition_columns_, transition_);
              });
    } else if (envelope) {
        apply(session, "Apply an envelope", "There are no velocities or values in these columns",
              [&](core::Pattern& pattern, const core::Block& block) {
                  return core::apply_envelope(pattern, block, transition_columns_, transition_,
                                              envelope_start_ / 100.0, envelope_end_ / 100.0);
              });
    }
}

void PatternTools::draw_transpose(Session& session) {
    edit_int("Semitones", semitones_, -core::highest_note, core::highest_note);
    if (finish("Transpose")) {
        apply(session, "Transpose", "There are no notes, or one would be too high or too low",
              [&](core::Pattern& pattern, const core::Block& block) {
                  return core::transpose_block(pattern, block, semitones_);
              });
    }
}

void PatternTools::draw_shift(Session& session) {
    edit_int("Lines down", lines_, -static_cast<std::int32_t>(core::EditLimits::lines),
             core::EditLimits::lines);
    ImGui::SetItemTooltip("Negative numbers move up. What leaves the selection comes in at its "
                          "other end.");
    if (finish("Shift")) {
        apply(session, "Shift lines", "", [&](core::Pattern& pattern, const core::Block& block) {
            core::shift_block(pattern, block, session.columns(), lines_);
            return true;
        });
    }
}

void PatternTools::draw_replace(Session& session) {
    ImGui::SetNextItemWidth(field_width());
    if (ImGui::BeginCombo("Column", field_name(replaced_))) {
        for (const auto field : fields) {
            if (ImGui::Selectable(field_name(field), field == replaced_) && field != replaced_) {
                replaced_ = field;
                from_ = to_ = shown_offset(field);
            }
        }
        ImGui::EndCombo();
    }
    edit_field("Replace", replaced_, from_);
    edit_field("With", replaced_, to_);
    if (finish("Replace")) {
        apply(session, "Replace values", "This value isn't there",
              [&](core::Pattern& pattern, const core::Block& block) {
                  return core::replace_in_block(pattern, block, replaced_, from_, to_);
              });
    }
}

void PatternTools::draw_effect(Session& session) {
    edit_hex("Effect", effect_, 0xFF, "%02X");
    edit_hex("Value", effect_value_, 0xFFFF, "%04X");
    ImGui::Checkbox("Only where notes are", &only_notes_);
    if (finish("Set")) {
        apply(session, "Set an effect", "There are no notes",
              [&](core::Pattern& pattern, const core::Block& block) {
                  return core::set_effect(pattern, block, static_cast<std::uint8_t>(effect_),
                                          static_cast<std::uint16_t>(effect_value_), only_notes_);
              });
    }
}

void PatternTools::draw_drawing(Session& session) {
    ImGui::TextUnformatted("What dragging in the pattern does while writing is on:");
    for (std::size_t i = 0; i < static_cast<std::size_t>(DrawTool::count); ++i) {
        const auto tool = static_cast<DrawTool>(i);
        if (ImGui::RadioButton(draw_tool_name(tool), session.draw_tool == tool)) {
            session.draw_tool = tool;
        }
        if (session.draw_tool == tool) {
            ImGui::SetItemDefaultFocus();
        }
    }
    if (session.draw_tool == DrawTool::brush || session.draw_tool == DrawTool::pick) {
        ImGui::SeparatorText("Columns of the brush");
        auto columns = session.brush_columns;
        choose_columns(columns);
        if (!columns.empty()) {
            session.brush_columns = columns;
        }
        if (session.draw_tool == DrawTool::brush && session.brush.empty()) {
            ImGui::TextUnformatted("The brush is empty. Play a chord or copy a block to it.");
        }
    }
    if (dialog_button("Close", 1, true) || cancelled()) {
        ImGui::CloseCurrentPopup();
    }
}

} // namespace tracker::app
