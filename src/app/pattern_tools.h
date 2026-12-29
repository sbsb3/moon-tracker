#pragma once

#include "app/session.h"
#include "core/pattern_edit.h"

#include <cstdint>
#include <string>

namespace tracker::app {

/// The windows with settings for the selected block. The settings stay for the next time.
class PatternTools {
public:
    /// Opens the window that Session::tool_window asks for, and draws the open one.
    void draw(Session& session);

private:
    void draw_transition(Session& session);
    void draw_transpose(Session& session);
    void draw_shift(Session& session);
    void draw_replace(Session& session);
    void draw_effect(Session& session);
    void draw_drawing(Session& session);
    /// The buttons at the end of a window. True if the tool should be used.
    bool finish(const char* label);
    /// Changes the pattern, or says why nothing happened.
    template <typename Change>
    void apply(Session& session, const char* name, const char* problem, Change change);

    std::string message_; ///< In the open window.

    core::Transition transition_;
    core::Columns transition_columns_{core::Field::value};
    std::int32_t noise_ = 0; ///< In percent, as the next two.
    std::int32_t envelope_start_ = 100;
    std::int32_t envelope_end_ = 0;

    std::int32_t semitones_ = 12;
    std::int32_t lines_ = 1;

    core::Field replaced_ = core::Field::module;
    std::uint32_t from_ = 0; ///< As in the pattern's events.
    std::uint32_t to_ = 0;

    std::uint32_t effect_ = 0;
    std::uint32_t effect_value_ = 0;
    bool only_notes_ = true;
};

/// Check boxes for the columns, in one line.
void choose_columns(core::Columns& columns);

/// "NN", "VV" and so on.
[[nodiscard]] const char* field_name(core::Field field);
[[nodiscard]] const char* draw_tool_name(DrawTool tool);

} // namespace tracker::app
