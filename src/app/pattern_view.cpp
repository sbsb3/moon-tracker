#include "app/pattern_tools.h"
#include "app/views.h"
#include "app/widgets.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace tracker::app {

namespace {

using editor::Field;

constexpr const char* brush_is_empty = "The brush is empty. Play a chord or copy a block to it";

struct NoteKey {
    ImGuiKey key;
    int semitone; ///< Above the C of the lower row.
};

/// Two rows of a US keyboard, laid out like a piano. Other keyboards have other keys there.
constexpr std::array note_keys{
    NoteKey{ImGuiKey_Z, 0},
    NoteKey{ImGuiKey_S, 1},
    NoteKey{ImGuiKey_X, 2},
    NoteKey{ImGuiKey_D, 3},
    NoteKey{ImGuiKey_C, 4},
    NoteKey{ImGuiKey_V, 5},
    NoteKey{ImGuiKey_G, 6},
    NoteKey{ImGuiKey_B, 7},
    NoteKey{ImGuiKey_H, 8},
    NoteKey{ImGuiKey_N, 9},
    NoteKey{ImGuiKey_J, 10},
    NoteKey{ImGuiKey_M, 11},
    NoteKey{ImGuiKey_Comma, 12},
    NoteKey{ImGuiKey_L, 13},
    NoteKey{ImGuiKey_Period, 14},
    NoteKey{ImGuiKey_Semicolon, 15},
    NoteKey{ImGuiKey_Slash, 16},
    NoteKey{ImGuiKey_Q, 12},
    NoteKey{ImGuiKey_2, 13},
    NoteKey{ImGuiKey_W, 14},
    NoteKey{ImGuiKey_3, 15},
    NoteKey{ImGuiKey_E, 16},
    NoteKey{ImGuiKey_R, 17},
    NoteKey{ImGuiKey_5, 18},
    NoteKey{ImGuiKey_T, 19},
    NoteKey{ImGuiKey_6, 20},
    NoteKey{ImGuiKey_Y, 21},
    NoteKey{ImGuiKey_7, 22},
    NoteKey{ImGuiKey_U, 23},
    NoteKey{ImGuiKey_I, 24},
    NoteKey{ImGuiKey_9, 25},
    NoteKey{ImGuiKey_O, 26},
    NoteKey{ImGuiKey_0, 27},
    NoteKey{ImGuiKey_P, 28},
    NoteKey{ImGuiKey_LeftBracket, 29},
    NoteKey{ImGuiKey_Equal, 30},
    NoteKey{ImGuiKey_RightBracket, 31},
    NoteKey{ImGuiKey_Enter, 33}, // Between them is Backspace.
};

constexpr std::int64_t page_lines = 16;
constexpr std::int32_t max_step = 64;

/// How many fields of a cell are shown.
std::size_t shown_fields(const Session& session) {
    return session.look.controls ? editor::field_count
                                 : static_cast<std::size_t>(Field::controller);
}

/// Columns of characters.
struct Layout {
    Layout(bool wide, std::size_t fields) {
        const std::array widths{3, 2, wide ? 4 : 2, 2, 2, 4};
        int position = 0;
        for (std::size_t i = 0; i < fields; ++i) {
            start[i] = position;
            width[i] = widths[i];
            position += widths[i] + 1;
        }
        track = position + 1;
    }
    std::array<int, editor::field_count> start{};
    std::array<int, editor::field_count> width{};
    int track = 0; ///< With the gap to the next track.
};

core::Block block_between(const Session::Cursor& a, const Session::Cursor& b) {
    return {std::min(a.track, b.track), std::min(a.line, b.line),
            std::max(a.track, b.track) - std::min(a.track, b.track) + 1,
            std::max(a.line, b.line) - std::min(a.line, b.line) + 1};
}

} // namespace

namespace {

void draw_name(Session& session, const core::Pattern& pattern, const char* label) {
    std::string name = pattern.name;
    if (edit_text(label, name, ImGui::GetFontSize() * 9)) {
        session.edit(
            "Rename the pattern",
            [&](core::Project& next) {
                core::pattern_for_slot(next, session.pattern_slot)->name = name;
            },
            std::format("pattern-name:{}", session.pattern_slot));
    }
    ImGui::SetItemTooltip("Name of the pattern");
}

/// One of the numbers of tracks and lines.
void draw_size(Session& session, const core::Pattern& pattern, bool of_lines) {
    auto tracks = static_cast<std::int32_t>(pattern.tracks);
    auto lines = static_cast<std::int32_t>(pattern.lines);
    const auto most = [](std::uint32_t limit, std::uint32_t other) {
        return static_cast<int>(std::min(limit, core::EditLimits::cells / std::max(other, 1U)));
    };
    const float unit = ImGui::GetFontSize();
    const bool resized =
        of_lines
            ? edit_number("Lines", lines, 1,
                          std::max(lines, most(core::EditLimits::lines, pattern.tracks)), unit * 7)
            : edit_number("Tracks", tracks, 1,
                          std::max(tracks, most(core::EditLimits::tracks, pattern.lines)),
                          unit * 6);
    if (resized) {
        session.edit("Resize the pattern", [&](core::Project& next) {
            return core::resize_pattern(*core::pattern_for_slot(next, session.pattern_slot),
                                        static_cast<std::uint32_t>(tracks),
                                        static_cast<std::uint32_t>(lines));
        });
    }
}

void draw_writing(Session& session) {
    ImGui::Checkbox("Write", &session.writing);
    ImGui::SetItemTooltip("Notes that you play are written into the pattern");
}

void draw_octave(Session& session) {
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
    ImGui::InputInt("Octave", &session.octave);
    session.octave = std::clamp(session.octave, 0, 9);
}

void draw_step(Session& session) {
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
    ImGui::InputInt("Step", &session.step);
    session.step = std::clamp(session.step, 0, max_step);
    ImGui::SetItemTooltip("Lines to move on after a note");
}

void draw_color(Session& session, const char* label, core::Color core::Pattern::* member) {
    auto color = session.pattern()->*member;
    if (!edit_color(label, color)) {
        return;
    }
    session.edit(
        "Change the colour of the pattern",
        [&](core::Project& next) {
            core::pattern_for_slot(next, session.pattern_slot)->*member = color;
        },
        std::format("pattern-color:{}:{}", session.pattern_slot, label));
}

void draw_height(Session& session) {
    constexpr std::int32_t least = 8;
    constexpr std::int32_t most = 256;
    auto height = static_cast<std::int32_t>(std::min<std::uint32_t>(
        session.pattern()->height == 0 ? core::PatternSlot::supertrack_height
                                       : session.pattern()->height,
        most));
    if (edit_number("Height in the timeline", height, least, most, ImGui::GetFontSize() * 8)) {
        session.edit("Change the pattern's height", [&](core::Project& next) {
            core::pattern_for_slot(next, session.pattern_slot)->height =
                static_cast<std::uint32_t>(height);
        });
    }
}

/// 16 x 16 buttons. With the mouse, dragging draws: the first pixel decides between on and off.
void draw_icon_editor(Session& session) {
    constexpr int side = core::IconPixel::side;
    using Icon = std::array<std::byte, 32>;
    const auto& pattern = *session.pattern();
    const auto icon = pattern.icon.value_or(Icon{});
    const auto color = [](const core::Color& c) { return IM_COL32(c.red, c.green, c.blue, 255); };
    const auto store = [&](const std::optional<Icon>& next_icon) {
        session.edit(
            "Change the icon of the pattern",
            [&](core::Project& next) {
                auto& target = *core::pattern_for_slot(next, session.pattern_slot);
                target.icon = next_icon;
                target.appearance = (target.appearance & ~core::Pattern::flag_no_icon) |
                                    (next_icon ? 0 : core::Pattern::flag_no_icon);
            },
            std::format("pattern-icon:{}", session.pattern_slot));
    };
    static_assert(sizeof(Icon) == side * side / 8);

    const float size = std::floor(ImGui::GetFontSize() * 0.7F);
    const auto origin = ImGui::GetCursorScreenPos();
    auto& list = *ImGui::GetWindowDrawList();
    auto* const storage = ImGui::GetStateStorage();
    const auto drawn_id = ImGui::GetID("drawn value");
    std::optional<Icon> changed;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            ImGui::PushID(y * side + x);
            if (x > 0) {
                ImGui::SameLine();
            }
            const bool pressed =
                ImGui::InvisibleButton("pixel", {size, size}, ImGuiButtonFlags_EnableNav);
            const core::IconPixel pixel(x, y);
            const bool set = pixel.in(icon);
            const auto corner = ImVec2{origin.x + static_cast<float>(x) * size,
                                       origin.y + static_cast<float>(y) * size};
            list.AddRectFilled(corner, {corner.x + size, corner.y + size},
                               color(set ? pattern.foreground : pattern.background));
            const bool by_mouse =
                ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
                ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
            if (by_mouse && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                storage->SetInt(drawn_id, set ? 0 : 1);
            }
            // The mouse has done its work before the button counts as pressed.
            const bool by_key = pressed && !ImGui::IsMouseReleased(ImGuiMouseButton_Left);
            const bool wanted = by_key ? !set : by_mouse ? storage->GetInt(drawn_id) != 0 : set;
            if (wanted != set) {
                changed = icon;
                (*changed)[pixel.byte] ^= pixel.bit;
            }
            ImGui::PopID();
        }
    }
    ImGui::PopStyleVar();
    list.AddRect(
        origin,
        {origin.x + size * static_cast<float>(side), origin.y + size * static_cast<float>(side)},
        session.theme.dim);
    const bool has_icon = pattern.icon.has_value();
    if (changed) {
        store(changed);
    }
    ImGui::BeginDisabled(!has_icon);
    if (ImGui::Button("No icon")) {
        store(std::nullopt);
    }
    ImGui::EndDisabled();
}

/// The columns of the selection.
void draw_columns(Session& session) {
    ImGui::BeginDisabled(!session.selection);
    auto columns = session.columns();
    choose_columns(columns);
    if (session.selection && !columns.empty()) {
        session.selected_columns = columns;
    }
    ImGui::EndDisabled();
}

} // namespace

void PatternView::draw_properties(Session& session) {
    // Each of them may change the song, so the pattern is asked for again.
    if (session.pattern() != nullptr) {
        draw_name(session, *session.pattern(), "Name");
        draw_size(session, *session.pattern(), false);
        draw_size(session, *session.pattern(), true);
        draw_height(session);
        draw_color(session, "Foreground", &core::Pattern::foreground);
        draw_color(session, "Background", &core::Pattern::background);
        draw_icon_editor(session);
    }
}

void PatternView::draw_settings(Session& session) {
    if (session.pattern() != nullptr) {
        draw_name(session, *session.pattern(), "Name");
        draw_size(session, *session.pattern(), false);
        draw_size(session, *session.pattern(), true);
    }
    draw_columns(session);
    draw_octave(session);
    draw_step(session);
}

void PatternView::draw_header(Session& session) {
    const float unit = ImGui::GetFontSize();
    begin_header(session, Panel::pattern, "Pattern");
    mode_button(session);
    if (header_fits(unit * 5)) {
        draw_writing(session);
    }
    if (session.draw_tool != DrawTool::none && header_fits(unit * 13)) {
        if (ImGui::SmallButton(draw_tool_name(session.draw_tool))) {
            session.draw_tool = DrawTool::none;
        }
        ImGui::SetItemTooltip("Dragging draws. Click to select by dragging again.");
    }
    if (header_fits(unit * 10)) {
        draw_octave(session);
    }
    if (header_fits(unit * 9)) {
        draw_step(session);
    }
    if (session.pattern() != nullptr) {
        if (header_fits(unit * 9)) {
            draw_name(session, *session.pattern(), "##name");
        }
        if (header_fits(unit * 10)) {
            draw_size(session, *session.pattern(), false);
        }
        if (header_fits(unit * 11)) {
            draw_size(session, *session.pattern(), true);
        }
    }
    end_row();
}

void PatternView::draw(Session& session, ImVec2 size) {
    if (!session.selection) {
        session.selected_columns = core::Columns::all();
    }
    if (static_cast<std::size_t>(session.cursor.field) >= shown_fields(session)) {
        session.cursor.field = Field::module;
    }
    // Notes end when their key goes up, whatever has the focus by then.
    std::erase_if(keys_down_, [&](const auto& pair) {
        if (ImGui::IsKeyDown(pair.first)) {
            return false;
        }
        session.release(pair.second);
        return true;
    });
    if (ImGui::BeginChild("pattern panel", size, ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (has_header(size)) {
            draw_header(session);
        }
        take_focus(session, Panel::pattern);
        ImGui::BeginChild("pattern", {}, ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar |
                              ImGuiWindowFlags_NoScrollWithMouse);
        track_focus(session, Panel::pattern);
        // The header may have changed the song, so ask again.
        if (const auto* pattern = session.pattern()) {
            if (session.focused == Panel::pattern && has_keys(session)) {
                handle_keys(session, *pattern);
            }
        }
        if (const auto* pattern = session.pattern();
            pattern != nullptr && pattern->tracks > 0 && pattern->lines > 0) {
            const float font_size = ImGui::GetStyle().FontSizeBase;
            ImGui::PushFont(nullptr, font_size * static_cast<float>(session.look.percent) / 100.0F);
            draw_cells(session, *pattern);
            ImGui::PopFont();
        } else {
            ImGui::TextUnformatted("No pattern is selected. Add one in the timeline.");
        }
        ImGui::EndChild();
    }
    ImGui::EndChild();
}

void PatternView::move(Session& session, std::int32_t tracks, std::int64_t lines, bool select) {
    const auto* pattern = session.pattern();
    if (select && !anchor_) {
        anchor_ = session.cursor;
    }
    session.move_cursor(lines);
    if (pattern->tracks > 0) {
        session.cursor.track = static_cast<std::uint32_t>(std::clamp<std::int64_t>(
            std::int64_t{session.cursor.track} + tracks, 0, pattern->tracks - 1));
    }
    if (select) {
        this->select(session, *anchor_);
    } else {
        anchor_.reset();
        session.selection.reset();
    }
}

void PatternView::select(Session& session, const Session::Cursor& anchor) {
    anchor_ = anchor;
    session.selection = block_between(anchor, session.cursor);
}

void PatternView::handle_keys(Session& session, const core::Pattern& pattern) {
    const auto& io = ImGui::GetIO();
    const bool shift = io.KeyMods == ImGuiMod_Shift;
    const bool plain = io.KeyMods == ImGuiMod_None;
    if (!plain && !shift) {
        return;
    }
    auto& cursor = session.cursor;
    const auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, true); };
    if (pressed(ImGuiKey_UpArrow)) {
        move(session, 0, -1, shift);
    }
    if (pressed(ImGuiKey_DownArrow)) {
        move(session, 0, 1, shift);
    }
    if (pressed(ImGuiKey_PageUp)) {
        move(session, 0, -page_lines, shift);
    }
    if (pressed(ImGuiKey_PageDown)) {
        move(session, 0, page_lines, shift);
    }
    if (pressed(ImGuiKey_Home)) {
        move(session, 0, -std::int64_t{pattern.lines}, shift);
    }
    if (pressed(ImGuiKey_End)) {
        move(session, 0, pattern.lines, shift);
    }
    if (pressed(ImGuiKey_Tab)) {
        move(session, shift ? -1 : 1, 0, false);
        cursor.field = Field::note;
    }
    for (const auto& [key, direction] :
         {std::pair{ImGuiKey_LeftArrow, -1}, std::pair{ImGuiKey_RightArrow, 1}}) {
        if (!pressed(key)) {
            continue;
        }
        if (shift) { // Whole cells are selected.
            move(session, direction, 0, true);
            continue;
        }
        const int field = static_cast<int>(cursor.field) + direction;
        const int fields = static_cast<int>(shown_fields(session));
        const auto track = cursor.track;
        if (field < 0 || field >= fields) {
            move(session, direction, 0, false);
            if (track != cursor.track) {
                cursor.field = field < 0 ? static_cast<Field>(fields - 1) : Field::note;
            }
        } else {
            move(session, 0, 0, false);
            cursor.field = static_cast<Field>(field);
        }
    }
    if (pressed(ImGuiKey_Escape) && session.selection) {
        anchor_.reset();
        session.selection.reset();
        session.used_key = ImGuiKey_Escape;
    } else if (pressed(ImGuiKey_Escape) && session.draw_tool != DrawTool::none) {
        session.draw_tool = DrawTool::none;
        session.used_key = ImGuiKey_Escape;
    }
    if (plain && pressed(ImGuiKey_Delete) && session.writing) {
        session.edit("Clear", [&](core::Project& next) {
            auto* target = core::pattern_for_slot(next, session.pattern_slot);
            if (session.selection) {
                core::clear_block(*target, *session.selection, session.columns());
            } else if (auto* event = core::cell(*target, cursor.track, cursor.line)) {
                editor::clear_field(*event, cursor.field);
            }
        });
        if (!session.selection) {
            session.move_cursor(session.step);
        }
    }
    type(session);
}

void PatternView::type(Session& session) {
    if (ImGui::GetIO().KeyMods != ImGuiMod_None || session.pattern() == nullptr) {
        return;
    }
    const auto& cursor = session.cursor;
    if (cursor.field == Field::note) {
        for (const auto& [position, semitone] : note_keys) {
            const auto key = session.key_at(position);
            if (!ImGui::IsKeyPressed(key, false)) {
                continue;
            }
            session.used_key = key;
            const int note = session.octave * 12 + semitone + 1;
            if (note <= core::highest_note) {
                session.press(static_cast<std::uint8_t>(note));
                keys_down_.emplace_back(key, static_cast<std::uint8_t>(note));
                session.write_note(static_cast<std::uint8_t>(note));
            }
        }
        return;
    }
    for (std::uint32_t digit = 0; digit < 16; ++digit) {
        const auto key =
            static_cast<ImGuiKey>(digit < 10 ? ImGuiKey_0 + static_cast<int>(digit)
                                             : ImGuiKey_A + static_cast<int>(digit) - 10);
        const auto keypad = static_cast<ImGuiKey>(ImGuiKey_Keypad0 + static_cast<int>(digit));
        const bool main_key = ImGui::IsKeyPressed(key, false);
        if (!main_key && !(digit < 10 && ImGui::IsKeyPressed(keypad, false))) {
            continue;
        }
        session.used_key = main_key ? key : keypad;
        if (session.writing) {
            session.edit(
                "Type a value",
                [&](core::Project& next) {
                    auto* target = core::pattern_for_slot(next, session.pattern_slot);
                    if (auto* event = core::cell(*target, cursor.track, cursor.line)) {
                        editor::type_digit(*event, cursor.field, digit, session.wide_modules());
                    }
                },
                std::format("cell:{}:{}:{}:{}", session.pattern_slot, cursor.track, cursor.line,
                            static_cast<int>(cursor.field)));
        }
    }
}

void PatternView::draw_stroke(Session& session, const Stroke& to) {
    const auto tool = session.draw_tool;
    const bool begins = !stroke_;
    const auto from = stroke_.value_or(to);
    if (!begins && from == to) {
        return;
    }
    if (begins) {
        session.document().history().end_merge();
    }
    stroke_ = to;
    if (tool == DrawTool::pick) {
        session.copy_to_brush({to.track, to.line, 1, 1}, session.brush_columns, true);
        return;
    }
    if (begins) {
        stroke_line_ = to.line;
        if (tool == DrawTool::brush && session.brush.empty()) {
            session.message = brush_is_empty;
        }
    }
    // All lines in between, because the mouse can skip some.
    const auto distance = std::int64_t{to.line} - from.line;
    const auto steps = std::max<std::int64_t>(std::abs(distance), 1);
    session.edit(
        "Draw",
        [&](core::Project& next) {
            auto& target = *core::pattern_for_slot(next, session.pattern_slot);
            for (std::int64_t i = begins ? 0 : std::min<std::int64_t>(std::abs(distance), 1);
                 i <= steps; ++i) {
                const auto line = static_cast<std::uint32_t>(from.line + distance * i / steps);
                const double part = static_cast<double>(i) / static_cast<double>(steps);
                const double level = from.level + (to.level - from.level) * part;
                auto* const event = core::cell(target, to.track, line);
                if (event == nullptr) {
                    continue;
                }
                switch (tool) {
                case DrawTool::brush:
                    session.brush.draw(target, to.track, line, stroke_line_, session.brush_columns);
                    break;
                case DrawTool::note_off:
                    *event = {.note = core::NoteEvent::note_off};
                    break;
                case DrawTool::velocity_levels:
                    event->velocity = static_cast<std::uint8_t>(
                        std::lround(level * (core::highest_velocity - 1)) + 1);
                    break;
                case DrawTool::value_levels:
                    event->value =
                        static_cast<std::uint16_t>(std::lround(level * modules::automation_max));
                    break;
                case DrawTool::erase_column:
                    editor::clear_field(*event, to.field);
                    break;
                case DrawTool::erase_cells:
                    *event = {};
                    break;
                default:
                    break;
                }
            }
        },
        "draw");
}

void PatternView::draw_cells(Session& session, const core::Pattern& pattern) {
    const auto fields = shown_fields(session);
    const Layout layout(session.wide_modules(), fields);
    if (const auto version = session.document().history().version();
        marks_version_ != version || marks_song_ != session.songs ||
        marks_slot_ != session.pattern_slot || marks_.size() != pattern.lines) {
        marks_ = editor::line_marks(pattern, editor::grid_of(session.project()));
        marks_version_ = version;
        marks_song_ = session.songs;
        marks_slot_ = session.pattern_slot;
    }
    const auto& theme = session.theme;
    const std::array field_colors{theme.note,       theme.velocity, theme.module,
                                  theme.controller, theme.effect,   theme.value};
    const float char_width = ImGui::CalcTextSize("0").x;
    const float line_height = ImGui::GetTextLineHeightWithSpacing();
    const auto origin = ImGui::GetCursorScreenPos();
    const auto area = ImGui::GetContentRegionAvail();
    if (area.x < char_width || area.y < line_height * 2) {
        return;
    }
    const float number_width = char_width * 6;
    const float track_width = char_width * static_cast<float>(layout.track);
    const float cells_top = origin.y + line_height;
    const auto rows = static_cast<std::int64_t>((area.y - line_height) / line_height);
    const auto visible_tracks =
        std::max(static_cast<std::uint32_t>((area.x - number_width) / track_width), 1U);
    auto& cursor = session.cursor;

    // Scrolling keeps the cursor in the middle, or the playing line.
    const auto playing = session.playing_line();
    const auto center = session.follow && playing ? *playing : cursor.line;
    const auto mouse_down = ImGui::IsMouseDown(ImGuiMouseButton_Left) && !session.navigating;
    const auto last_top = std::max<std::int64_t>(pattern.lines - rows, 0);
    if (!mouse_down || (session.follow && playing)) { // Or the cells would move under the mouse.
        top_line_ = std::clamp<std::int64_t>(center - rows / 2, 0, last_top);
    }
    first_track_ = std::min(first_track_, cursor.track);
    if (cursor.track >= first_track_ + visible_tracks) {
        first_track_ = cursor.track - visible_tracks + 1;
    }

    ImGui::InvisibleButton("cells", area);
    const bool hovered = ImGui::IsItemHovered();
    const auto mouse = ImGui::GetIO().MousePos;
    if (hovered && ImGui::GetIO().MouseWheel != 0.0F) {
        move(session, 0, -std::lround(ImGui::GetIO().MouseWheel * 3.0F), false);
    }
    const bool active = ImGui::IsItemActive();
    const auto& io = ImGui::GetIO();
    const bool panning =
        (active && session.navigating && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) ||
        (ImGui::IsWindowHovered() && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0F));
    panned_ = panning || (panned_ && !ImGui::IsItemActivated());
    if (panning) {
        pan_.x += io.MouseDelta.x;
        pan_.y += io.MouseDelta.y;
        const auto lines = static_cast<std::int64_t>(pan_.y / line_height);
        const auto tracks = static_cast<std::int64_t>(pan_.x / track_width);
        pan_.x -= static_cast<float>(tracks) * track_width;
        pan_.y -= static_cast<float>(lines) * line_height;
        // The cursor comes along, because the view is always around it.
        const auto top = std::clamp<std::int64_t>(top_line_ - lines, 0, last_top);
        if (top != top_line_) {
            top_line_ = top;
            cursor.line = static_cast<std::uint32_t>(
                std::min<std::int64_t>(top + rows / 2, pattern.lines - 1));
        }
        const auto shown = std::min(visible_tracks, pattern.tracks);
        first_track_ = static_cast<std::uint32_t>(
            std::clamp<std::int64_t>(first_track_ - tracks, 0, pattern.tracks - shown));
        cursor.track = std::clamp(cursor.track, first_track_, first_track_ + shown - 1);
    } else if (!active) {
        pan_ = {};
    }
    const auto cell_under_mouse = [&] {
        const auto column = static_cast<int>((mouse.x - origin.x - number_width) / char_width);
        Session::Cursor target;
        target.line = static_cast<std::uint32_t>(std::clamp<std::int64_t>(
            top_line_ + static_cast<std::int64_t>((mouse.y - cells_top) / line_height), 0,
            pattern.lines - 1));
        const auto track = static_cast<std::uint32_t>(std::max(column, 0) / layout.track);
        target.track = std::min(first_track_ + track, pattern.tracks - 1);
        for (std::size_t i = 0; i < fields; ++i) {
            if (std::max(column, 0) % layout.track >= layout.start[i]) {
                target.field = static_cast<Field>(i);
            }
        }
        return target;
    };
    const auto place_cursor = [&](const Session::Cursor& target) {
        cursor = target;
        anchor_.reset();
        session.selection.reset();
    };
    const bool draws = session.draw_tool != DrawTool::none && session.writing;
    if (stroke_ && (!active || !draws)) {
        stroke_.reset();
        session.document().history().end_merge();
    }
    if (draws && active && !session.navigating && (stroke_ || mouse.y >= cells_top)) {
        auto target = cell_under_mouse();
        const bool levels = session.draw_tool == DrawTool::velocity_levels ||
                            session.draw_tool == DrawTool::value_levels;
        if (stroke_ && levels) {
            target.track = stroke_->track; // Sideways is the level.
        }
        if (stroke_) {
            target.field = stroke_->field;
        }
        const float left =
            origin.x + number_width +
            track_width * (static_cast<float>(target.track) - static_cast<float>(first_track_));
        const float level = (mouse.x - left) / (track_width - char_width * 2);
        place_cursor(target);
        draw_stroke(session, {target.track, target.line,
                              levels ? std::clamp(static_cast<double>(level), 0.0, 1.0) : 0.0,
                              target.field});
    } else if (mouse.y >= cells_top) {
        const auto target = cell_under_mouse();
        if (session.navigating) {
            // Only a click places the cursor.
            if (ImGui::IsItemDeactivated() && hovered && !panned_) {
                place_cursor(target);
            }
        } else if (ImGui::IsItemActivated() && !io.KeyShift) {
            place_cursor(target);
        } else if (active && (target.track != cursor.track || target.line != cursor.line)) {
            const auto anchor = anchor_.value_or(cursor);
            cursor = target;
            select(session, anchor);
        }
        if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
            const auto block = session.block();
            if (target.track < block.track || target.track >= block.track + block.tracks ||
                target.line < block.line || target.line >= block.line + block.lines) {
                place_cursor(target);
            }
            ImGui::SetWindowFocus();
            session.open_menu_here(Panel::pattern);
        }
    }

    auto& list = *ImGui::GetWindowDrawList();
    list.AddRectFilled(origin, {origin.x + area.x, origin.y + area.y}, theme.background);
    list.PushClipRect(origin, {origin.x + area.x, origin.y + area.y}, true);
    const auto last_track = std::min(first_track_ + visible_tracks + 1, pattern.tracks);
    const float used_width =
        number_width + track_width * static_cast<float>(last_track - first_track_);
    for (std::uint32_t track = first_track_; track < last_track; ++track) {
        const float x =
            origin.x + number_width + track_width * static_cast<float>(track - first_track_);
        list.AddText({x, origin.y}, theme.dim,
                     // Effects count tracks from 0, in hexadecimal.
                     (session.look.hexadecimal ? std::format("Track {:02X}", track)
                                               : std::format("Track {}", track + 1))
                         .c_str());
    }
    for (std::int64_t row = 0; row <= rows && top_line_ + row < pattern.lines; ++row) {
        const auto line = static_cast<std::uint32_t>(top_line_ + row);
        const float y = cells_top + line_height * static_cast<float>(row);
        const ImVec2 line_end{origin.x + used_width, y + line_height};
        const auto mark = marks_[line];
        if (mark != editor::LineMark::none) {
            list.AddRectFilled({origin.x, y}, line_end,
                               mark == editor::LineMark::bar ? theme.beat : theme.stripe);
        }
        if (playing == line) {
            list.AddRectFilled({origin.x, y}, line_end, theme.playhead);
        }
        list.AddText(
            {origin.x + char_width / 2, y}, mark != editor::LineMark::none ? theme.text : theme.dim,
            (session.look.hexadecimal
                 ? std::format("{:5X}", line + static_cast<std::uint32_t>(session.look.first_line))
                 : std::format("{:5}", line + static_cast<std::uint32_t>(session.look.first_line)))
                .c_str());
        for (std::uint32_t track = first_track_; track < last_track; ++track) {
            const float x =
                origin.x + number_width + track_width * static_cast<float>(track - first_track_);
            const bool selected = session.selection && session.selection->contains(track, line);
            const bool whole = session.columns() == core::Columns::all();
            if (selected && whole) {
                list.AddRectFilled({x - char_width / 2, y},
                                   {x + track_width - char_width / 2, y + line_height},
                                   theme.selection);
            }
            const auto event = pattern.event_at(track, line);
            const double level =
                !draws ? 0.0
                : session.draw_tool == DrawTool::velocity_levels && event.velocity != 0
                    ? (event.velocity - 1.0) / (core::highest_velocity - 1)
                : session.draw_tool == DrawTool::value_levels
                    ? std::min(event.value / double{modules::automation_max}, 1.0)
                    : 0.0;
            if (level > 0.0) {
                list.AddRectFilled({x, y},
                                   {x + (track_width - char_width * 2) * static_cast<float>(level),
                                    y + line_height - 1},
                                   theme.level_bar);
            }
            for (std::size_t i = 0; i < fields; ++i) {
                const auto field = static_cast<Field>(i);
                const float field_x = x + char_width * static_cast<float>(layout.start[i]);
                if (selected && !whole && session.columns().contains(field)) {
                    const float right = field_x + char_width * static_cast<float>(layout.width[i]);
                    list.AddRectFilled({field_x - char_width / 2, y},
                                       {right + char_width / 2, y + line_height}, theme.selection);
                }
                if (cursor.line == line && cursor.track == track && cursor.field == field) {
                    const ImVec2 from{field_x - 1, y};
                    const ImVec2 to{field_x + char_width * static_cast<float>(layout.width[i]) + 1,
                                    y + line_height - 1};
                    list.AddRectFilled(from, to, theme.cursor_fill);
                    if (session.focused == Panel::pattern) {
                        list.AddRect(from, to, theme.cursor);
                    }
                }
                const auto shown = editor::field_text(event, field, session.wide_modules());
                list.AddText({field_x, y}, shown[0] == '-' ? theme.grid : field_colors[i],
                             shown.c_str());
            }
        }
    }
    list.PopClipRect();
}

void PatternView::perform(Session& session, Action action) {
    const auto* pattern = session.pattern();
    if (pattern == nullptr) {
        return;
    }
    const auto block = session.block();
    const auto columns = session.columns();
    const auto edit = [&](const char* name, auto change) {
        return session.edit(name, [&](core::Project& next) {
            return change(*core::pattern_for_slot(next, session.pattern_slot));
        });
    };
    const auto transpose = [&](std::int32_t semitones) {
        edit("Transpose", [&](core::Pattern& target) {
            return core::transpose_block(target, block, semitones);
        });
    };
    const auto clear = [&](core::Pattern& target) {
        core::clear_block(target, block, columns);
        return true;
    };
    switch (action) {
    case Action::cut:
        session.clipboard = core::copy_block(*pattern, block, columns);
        edit("Cut", clear);
        break;
    case Action::copy:
        session.clipboard = core::copy_block(*pattern, block, columns);
        break;
    case Action::paste:
        if (!session.clipboard.events.empty()) {
            // The selection's corner, because the cursor can be at either end of it.
            edit("Paste", [&](core::Pattern& target) {
                core::paste(target, block.track, block.line, session.clipboard);
                return true;
            });
        }
        break;
    case Action::select_all:
        session.selection = core::Block{0, 0, pattern->tracks, pattern->lines};
        anchor_ = Session::Cursor{};
        break;
    case Action::select_begin:
        // A selection keeps its other end.
        begin_ = session.cursor;
        begin_slot_ = session.pattern_slot;
        select(session, session.selection ? Session::Cursor{block.track + block.tracks - 1,
                                                            block.line + block.lines - 1}
                                          : session.cursor);
        break;
    case Action::select_end:
        if (begin_ && begin_slot_ == session.pattern_slot && begin_->track < pattern->tracks &&
            begin_->line < pattern->lines) {
            select(session, *begin_);
        } else {
            select(session, {block.track, block.line});
        }
        break;
    case Action::duplicate_block:
        if (block.line + block.lines >= pattern->lines) {
            session.message = "There is no room below the block";
        } else if (edit("Repeat the block", [&](core::Pattern& target) {
                       core::paste(target, block.track, block.line + block.lines,
                                   core::copy_block(target, block, columns));
                       return true;
                   })) {
            // The copy, so that it can be repeated again.
            const auto lines = std::min(block.lines, pattern->lines - block.line - block.lines);
            session.cursor.track = block.track + block.tracks - 1;
            session.cursor.line = block.line + block.lines + lines - 1;
            select(session, {block.track, block.line + block.lines});
        }
        break;
    case Action::pattern_properties:
        session.show_pattern_properties = true;
        break;
    case Action::note_off:
        session.write_note(core::NoteEvent::note_off);
        break;
    case Action::insert_line:
        edit("Insert a line", [&](core::Pattern& target) {
            core::insert_line(target, session.cursor.line, block.track, block.tracks);
            return true;
        });
        break;
    case Action::delete_line:
        edit("Delete a line", [&](core::Pattern& target) {
            core::delete_line(target, session.cursor.line, block.track, block.tracks);
            return true;
        });
        break;
    case Action::transpose_up:
        transpose(1);
        break;
    case Action::transpose_down:
        transpose(-1);
        break;
    case Action::transpose_octave_up:
        transpose(12);
        break;
    case Action::transpose_octave_down:
        transpose(-12);
        break;
    default:
        perform_tool(session, *pattern, action);
        break;
    }
}

void PatternView::perform_brush(Session& session, const core::Pattern& pattern, Action action) {
    const auto block = session.block();
    const bool goes_on = action == Action::play_note_next || action == Action::play_line_next;
    if (action == Action::copy_to_brush) {
        session.message = session.copy_to_brush(block, session.columns(), false)
                              ? "Copied to the brush"
                              : "Nothing is there";
    } else if (action == Action::paste_brush) {
        if (session.brush.empty()) {
            session.message = brush_is_empty;
            return;
        }
        session.edit("Paste the brush", [&](core::Project& next) {
            core::paste(*core::pattern_for_slot(next, session.pattern_slot), block.track,
                        block.line, session.brush.clip());
        });
    } else if (session.auditioning() && !goes_on) {
        return; // The key repeats, but the notes should last.
    } else if (action == Action::play_brush) {
        session.play_brush();
        if (session.brush.empty()) {
            session.message = brush_is_empty;
        }
    } else {
        const auto& cursor = session.cursor;
        const bool whole = action == Action::play_line || action == Action::play_line_next;
        const auto cells = whole ? core::Block{0, cursor.line, pattern.tracks, 1}
                                 : core::Block{cursor.track, cursor.line, 1, 1};
        if (!session.copy_to_brush(cells, core::Columns::all(), true) && !goes_on) {
            session.message = "Nothing is there";
        }
        if (goes_on) {
            session.move_cursor(1);
        }
    }
}

void PatternView::perform_tool(Session& session, const core::Pattern& pattern, Action action) {
    const auto block = session.block();
    const auto columns = session.columns();
    /// Changes the pattern, or says why that isn't possible.
    const auto edit = [&](const char* name, const char* problem, auto change) {
        if (!session.edit(name, [&](core::Project& next) {
                return change(*core::pattern_for_slot(next, session.pattern_slot));
            })) {
            session.message = problem;
        }
    };
    const auto shift = [&](std::int64_t lines) {
        edit("Shift lines", "", [&](core::Pattern& target) {
            core::shift_block(target, block, columns, lines);
            return true;
        });
    };
    switch (action) {
    case Action::select_track:
        anchor_ = Session::Cursor{block.track, 0};
        session.selection = core::Block{block.track, 0, block.tracks, pattern.lines};
        break;
    case Action::select_column: {
        const core::Columns only(session.cursor.field);
        if (!session.selection) {
            select(session, session.cursor);
        }
        session.selected_columns = session.selected_columns == only ? core::Columns::all() : only;
        break;
    }
    case Action::paste_and_mix:
        edit("Paste where nothing is", "Nothing was copied, or there is no empty place for it",
             [&](core::Pattern& target) {
                 core::paste_and_mix(target, block.track, block.line, session.clipboard);
                 return true;
             });
        break;
    case Action::play_note:
    case Action::play_note_next:
    case Action::play_line:
    case Action::play_line_next:
    case Action::play_brush:
    case Action::copy_to_brush:
    case Action::paste_brush:
        perform_brush(session, pattern, action);
        break;
    case Action::set_pitch:
        session.write_note(core::NoteEvent::set_pitch);
        break;
    case Action::previous_track:
        session.write_note(core::NoteEvent::previous_track);
        break;
    case Action::stop_module:
        session.write_note(core::NoteEvent::stop_module);
        break;
    case Action::transpose:
        session.tool_window = ToolWindow::transpose;
        break;
    case Action::interpolate:
        edit("Interpolate", "Select lines whose first and last have the same controller or effect",
             [&](core::Pattern& target) {
                 return core::interpolate(target, block, core::Columns(Field::value));
             });
        break;
    case Action::interpolate_velocity:
        edit("Interpolate velocities", "Select lines whose first and last have a velocity",
             [&](core::Pattern& target) {
                 return core::interpolate(target, block, core::Columns(Field::velocity));
             });
        break;
    case Action::interpolator:
        session.tool_window = ToolWindow::transition;
        break;
    case Action::shift_up:
        shift(-1);
        break;
    case Action::shift_down:
        shift(1);
        break;
    case Action::shift_lines:
        session.tool_window = ToolWindow::shift;
        break;
    case Action::place_evenly:
        edit("Place evenly", "",
             [&](core::Pattern& target) { return core::place_evenly(target, block); });
        break;
    case Action::reverse_block:
        edit("Reverse", "", [&](core::Pattern& target) {
            core::reverse_block(target, block, columns);
            return true;
        });
        break;
    case Action::replace_values:
        session.tool_window = ToolWindow::replace;
        break;
    case Action::set_effect:
        session.tool_window = ToolWindow::effect;
        break;
    case Action::draw_tools:
        session.tool_window = ToolWindow::draw;
        break;
    case Action::clear_pattern:
        edit("Clear the pattern", "", [](core::Pattern& target) {
            core::clear_block(target, {0, 0, target.tracks, target.lines});
            return true;
        });
        break;
    case Action::shrink_pattern:
        edit("Halve the lines", "The pattern has only one line", core::shrink_pattern);
        break;
    case Action::expand_pattern:
        edit("Double the lines", "The pattern would get too long", core::expand_pattern);
        break;
    case Action::slice_pattern:
        if (const bool heard =
                core::slice_is_heard(session.project(), session.pattern_slot, session.cursor.line);
            !session.edit("Split the pattern", [&](core::Project& next) {
                return core::slice_pattern(next, session.pattern_slot, session.cursor.line)
                    .has_value();
            })) {
            session.message = "Put the cursor below the first line";
        } else if (heard) {
            session.message = slice_warning;
        }
        break;
    case Action::step_up:
        session.step = std::min(session.step + 1, max_step);
        break;
    case Action::step_down:
        session.step = std::max(session.step - 1, 0);
        break;
    case Action::toggle_controls:
        session.look.controls = !session.look.controls;
        break;
    case Action::toggle_hexadecimal:
        session.look.hexadecimal = !session.look.hexadecimal;
        break;
    case Action::larger_pattern:
        session.look.set_percent(session.look.percent + 10);
        break;
    case Action::smaller_pattern:
        session.look.set_percent(session.look.percent - 10);
        break;
    default:
        break;
    }
}

} // namespace tracker::app
