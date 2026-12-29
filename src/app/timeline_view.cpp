#include "app/views.h"
#include "app/widgets.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace tracker::app {

namespace {

constexpr std::int32_t row_units = core::PatternSlot::supertrack_height;
constexpr float normal_height = row_units; ///< Of a pattern, in the song's units.
constexpr float min_line_width = 0.25F;
constexpr float max_line_width = 32.0F;
constexpr std::int32_t farthest = core::EditLimits::position;

/// The pattern of a clone, or the slot itself.
std::size_t source_of(const core::Project& project, std::size_t slot) {
    const auto* clone = std::get_if<core::PatternClone>(&project.patterns[slot].content);
    return clone ? static_cast<std::size_t>(clone->source) : slot;
}

/// The nearest place of the grid.
std::int32_t snapped(double value, std::int32_t snap) {
    return static_cast<std::int32_t>(std::clamp(std::floor(value / snap + 0.5) * snap,
                                                -static_cast<double>(farthest),
                                                static_cast<double>(farthest)));
}

/// The last place of the grid that isn't behind the value.
std::int32_t snapped_down(double value, std::int32_t snap) {
    return static_cast<std::int32_t>(std::clamp(std::floor(value / snap) * snap,
                                                -static_cast<double>(farthest),
                                                static_cast<double>(farthest)));
}

float height_of(const core::Pattern& pattern) {
    constexpr std::uint32_t least = 8;
    constexpr std::uint32_t most = 1024; // Files can ask for anything.
    return pattern.height == 0 ? normal_height
                               : static_cast<float>(std::clamp(pattern.height, least, most));
}

/// Those that nobody chose, black on white, are replaced by the theme's.
bool has_colors(const core::Pattern& pattern) {
    const core::Pattern plain;
    return pattern.foreground != plain.foreground || pattern.background != plain.background;
}

ImU32 color_of(const core::Color& color) {
    return IM_COL32(color.red, color.green, color.blue, 255);
}

/// Draws the pixels that are set. Returns how many rectangles it took.
int draw_icon_pixels(ImDrawList& list, const std::array<std::byte, 32>& icon, ImVec2 position,
                     float size, ImU32 color) {
    constexpr int side = core::IconPixel::side;
    const float pixel = size / side;
    int count = 0;
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const int first = x;
            while (x < side && core::IconPixel(x, y).in(icon)) {
                ++x;
            }
            if (x > first) {
                ++count;
                list.AddRectFilled({position.x + pixel * static_cast<float>(first),
                                    position.y + pixel * static_cast<float>(y)},
                                   {position.x + pixel * static_cast<float>(x),
                                    position.y + pixel * static_cast<float>(y + 1)},
                                   color);
            }
        }
    }
    return count;
}

/// Between two places that snapped() or a file gave.
std::int32_t difference(std::int32_t to, std::int32_t from) {
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(
        std::int64_t{to} - from, -2 * std::int64_t{farthest}, 2 * std::int64_t{farthest}));
}

void draw_follow(Session& session) {
    ImGui::Checkbox("Follow", &session.follow);
    ImGui::SetItemTooltip("The views move along with the song");
}

} // namespace

struct TimelineView::Mapping {
    ImVec2 origin; ///< Of the canvas.
    ImVec2 corner; ///< The opposite one.
    float ruler = 0;
    float unit = 1;  ///< Pixels of the design on the screen.
    float line = 1;  ///< Pixels for a line of the song.
    float row = 1;   ///< Pixels for a unit from one supertrack to the next.
    double left = 0; ///< The line and the unit where the contents begin.
    double top = 0;
    bool vertical = false;

    [[nodiscard]] ImVec2 turned(float along, float across) const {
        return vertical ? ImVec2(across, along) : ImVec2(along, across);
    }
    /// Its own inverse, so it also gives a place as "along" and "across".
    [[nodiscard]] ImVec2 turned(ImVec2 place) const { return turned(place.x, place.y); }
    [[nodiscard]] ImVec2 point(double song_line, double song_row) const {
        const auto from = turned(origin);
        return turned(from.x + static_cast<float>(song_line - left) * line,
                      from.y + ruler + static_cast<float>(song_row - top) * row);
    }
    [[nodiscard]] double line_at(ImVec2 place) const {
        return left + (turned(place).x - turned(origin).x) / line;
    }
    [[nodiscard]] double row_at(ImVec2 place) const {
        return top + (turned(place).y - turned(origin).y - ruler) / row;
    }
    [[nodiscard]] bool in_ruler(ImVec2 place) const {
        return turned(place).y < turned(origin).y + ruler;
    }
    /// How many lines are visible.
    [[nodiscard]] float length() const { return (turned(corner).x - turned(origin).x) / line; }
};

void TimelineView::show(const Session& session, float length) {
    const auto reveal = [&](std::int32_t line) {
        const auto start = static_cast<float>(line);
        if (start < scroll_x_ || start + 1.0F > scroll_x_ + length) {
            scroll_x_ = start - length / 8;
        }
    };
    if (shown_ != session.pattern_slot && session.pattern() != nullptr) {
        shown_ = session.pattern_slot;
        const auto& slot = session.project().patterns[session.pattern_slot];
        reveal(slot.x);
        scroll_y_ = std::min(scroll_y_, static_cast<float>(slot.y));
    }
    if (shown_cursor_ != session.timeline_cursor) {
        shown_cursor_ = session.timeline_cursor;
        reveal(session.timeline_cursor);
    }
}

void TimelineView::draw_grid(Session& session) {
    auto& look = session.timeline_look;
    auto columns = look.columns;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
    if (ImGui::InputInt("Grid", &columns)) {
        look.set_grid(columns, look.rows);
    }
    ImGui::SetItemTooltip("Patterns move in steps of this many lines");
}

void TimelineView::draw_settings(Session& session) {
    draw_grid(session);
    auto& look = session.timeline_look;
    auto rows = look.rows;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
    if (ImGui::InputInt("Grid of the rows", &rows)) {
        look.set_grid(look.columns, rows);
    }
    ImGui::SetItemTooltip("The same from row to row. A supertrack has 32 of these steps.");
    bool from_one = session.look.first_line == 1;
    if (ImGui::Checkbox("Count lines from 1", &from_one)) {
        session.look.first_line = from_one ? 1 : 0;
    }
    ImGui::SetItemTooltip("Here and in the pattern. Effects always count from 0.");
    draw_follow(session);
}

void TimelineView::draw_header(Session& session) {
    const float unit = ImGui::GetFontSize();
    begin_header(session, Panel::timeline, "Timeline");
    mode_button(session);
    const auto button = [&](const char* label, Action action, bool enabled) {
        if (!header_fits(ImGui::CalcTextSize(label, nullptr, true).x + unit)) {
            return;
        }
        ImGui::BeginDisabled(!enabled);
        if (ImGui::Button(label)) {
            perform(session, action);
        }
        ImGui::EndDisabled();
    };
    const bool any = session.pattern() != nullptr;
    button("New", Action::add_pattern, true);
    button("Clone", Action::clone_pattern, any);
    button("Duplicate", Action::duplicate_pattern, any);
    if (header_fits(unit * 9)) {
        draw_grid(session);
    }
    if (header_fits(unit * 6)) {
        draw_follow(session);
    }
    const auto check = [&](const char* label, Action action, bool on, const char* help) {
        if (!header_fits(ImGui::CalcTextSize(label).x + ImGui::GetFrameHeight() * 2)) {
            return;
        }
        if (ImGui::Checkbox(label, &on)) {
            perform(session, action);
        }
        ImGui::SetItemTooltip("%s", help);
    };
    check("Supertracks", Action::toggle_supertracks, session.project().has_supertracks(),
          "Patterns in the same row share their tracks, so one can change or end the notes of "
          "another");
    if (const auto* pattern = session.pattern();
        pattern != nullptr && session.project().has_supertracks()) {
        check("Keep notes", Action::toggle_keep_notes,
              (pattern->appearance & core::Pattern::flag_keep_notes) != 0,
              "Notes sound on after the end of the selected pattern");
    }
    end_row();
}

void TimelineView::draw(Session& session, ImVec2 size) {
    if (ImGui::BeginChild("timeline panel", size, ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (has_header(size)) {
            draw_header(session);
        }
        take_focus(session, Panel::timeline);
        ImGui::BeginChild("timeline", {}, ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar |
                              ImGuiWindowFlags_NoScrollWithMouse);
        track_focus(session, Panel::timeline);
        if (session.focused == Panel::timeline && has_keys(session)) {
            handle_keys(session);
        }
        draw_canvas(session);
        ImGui::EndChild();
    }
    ImGui::EndChild();
}

bool TimelineView::move_cursor(Session& session) {
    const auto mods = ImGui::GetIO().KeyMods;
    const auto& look = session.timeline_look;
    const std::int64_t step = mods == ImGuiMod_Shift ? 1 : look.step();
    const std::int64_t line = session.timeline_cursor;
    for (const auto& [key, target] :
         {std::pair{ImGuiKey_PageUp, line - step}, std::pair{ImGuiKey_PageDown, line + step},
          std::pair{ImGuiKey_Home, std::int64_t{0}},
          std::pair{ImGuiKey_End, core::song_end(session.project())}}) {
        if (ImGui::IsKeyPressed(key, true)) {
            session.used_key = key;
            session.seek(target);
            return true;
        }
    }
    return false;
}

void TimelineView::handle_keys(Session& session) {
    const auto mods = ImGui::GetIO().KeyMods;
    if (mods != ImGuiMod_None && mods != ImGuiMod_Shift && mods != ImGuiMod_Alt) {
        return;
    }
    const auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, true); };
    if (pressed(ImGuiKey_Escape) && session.patterns().slots().size() > 1) {
        session.select_pattern(session.pattern_slot);
        session.used_key = ImGuiKey_Escape;
    }
    if (mods == ImGuiMod_None && ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
        session.used_key = ImGuiKey_Enter;
        if (session.pattern() != nullptr) {
            session.focus_request = Panel::pattern;
        }
    }
    if (mods != ImGuiMod_Alt && move_cursor(session)) {
        return;
    }
    const int dx = (pressed(ImGuiKey_RightArrow) ? 1 : 0) - (pressed(ImGuiKey_LeftArrow) ? 1 : 0);
    const int dy = (pressed(ImGuiKey_DownArrow) ? 1 : 0) - (pressed(ImGuiKey_UpArrow) ? 1 : 0);
    if (dx == 0 && dy == 0) {
        return;
    }
    session.used_key = dx > 0   ? ImGuiKey_RightArrow
                       : dx < 0 ? ImGuiKey_LeftArrow
                       : dy > 0 ? ImGuiKey_DownArrow
                                : ImGuiKey_UpArrow;
    const auto& look = session.timeline_look;
    const int lines = look.vertical ? dy : dx;
    const int rows = look.vertical ? dx : dy;
    if (mods == ImGuiMod_Alt && session.pattern() != nullptr) {
        session.edit(
            "Move the patterns",
            [&](core::Project& next) {
                return core::move_patterns(next, session.patterns().slots(), lines * look.step(),
                                           rows * look.rows);
            },
            "move-patterns");
        shown_ = static_cast<std::size_t>(-1);
        return;
    }
    go(session, lines, rows, mods == ImGuiMod_Shift);
}

void TimelineView::go(Session& session, int lines, int rows, bool add) {
    const auto& project = session.project();
    if (session.pattern() == nullptr) {
        for (std::size_t i = 0; i < project.patterns.size(); ++i) {
            if (project.pattern_for_slot(i) != nullptr) {
                session.select_pattern(i);
                return;
            }
        }
        return;
    }
    // Distances across count more.
    const auto selected = session.pattern_slot;
    const auto& from = project.patterns[selected];
    double best = std::numeric_limits<double>::max();
    std::size_t target = selected;
    for (std::size_t i = 0; i < project.patterns.size(); ++i) {
        const auto& to = project.patterns[i];
        const double right = static_cast<double>(to.x) - static_cast<double>(from.x);
        const double down = static_cast<double>(to.y) - static_cast<double>(from.y);
        const double along = right * lines + down * rows;
        const double across = std::abs(right * rows) + std::abs(down * lines);
        if (i == selected || project.pattern_for_slot(i) == nullptr || along <= 0.0) {
            continue;
        }
        if (along + across * 4 < best) {
            best = along + across * 4;
            target = i;
        }
    }
    if (add) {
        auto slots = session.patterns().slots();
        slots.push_back(target);
        session.select_patterns(std::move(slots), target);
    } else {
        session.select_pattern(target);
    }
}

void TimelineView::draw_canvas(Session& session) {
    const bool vertical = session.timeline_look.vertical;
    const auto origin = ImGui::GetCursorScreenPos();
    const auto area = ImGui::GetContentRegionAvail();
    const float unit = ImGui::GetFontSize() / 13.0F;
    const float ruler =
        vertical ? ImGui::CalcTextSize("000000").x : ImGui::GetTextLineHeightWithSpacing();
    if (area.x < 1 || area.y < 1 || (vertical ? area.x : area.y) < ruler) {
        return;
    }
    const auto mapping = [&] {
        // Side by side, patterns need more space for their names.
        return Mapping{origin,
                       {origin.x + area.x, origin.y + area.y},
                       ruler,
                       unit,
                       line_width_ * unit,
                       vertical ? unit * 3 : unit,
                       scroll_x_,
                       scroll_y_,
                       vertical};
    };
    auto map = mapping();
    const auto& io = ImGui::GetIO();
    ImGui::InvisibleButton("canvas", area);
    const bool hovered = ImGui::IsItemHovered();
    if (hovered && io.MouseWheel != 0.0F) {
        if (io.KeyShift != io.KeyCtrl) { // Sideways or up and down, whichever the song's way is.
            if (io.KeyShift != vertical) {
                scroll_x_ -= io.MouseWheel * 40 / line_width_;
            } else {
                scroll_y_ -= io.MouseWheel * normal_height;
            }
        } else { // Around the mouse.
            const auto line = map.line_at(io.MousePos);
            line_width_ = std::clamp(line_width_ * std::exp2(io.MouseWheel / 2), min_line_width,
                                     max_line_width);
            map = mapping();
            scroll_x_ += static_cast<float>(line - map.line_at(io.MousePos));
        }
        map = mapping();
    }
    if (hovered && io.MouseWheelH != 0.0F) {
        (vertical ? scroll_y_ : scroll_x_) -= io.MouseWheelH * 40 / (vertical ? 1 : line_width_);
    }
    if ((ImGui::IsWindowHovered() && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0F)) ||
        (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left) &&
         drag_.kind == CanvasDrag::Kind::view)) {
        const auto moved = map.turned(io.MouseDelta);
        scroll_x_ -= moved.x / map.line;
        scroll_y_ -= moved.y / map.row;
    }
    show(session, map.length());
    map = mapping();
    use_mouse(session, map);

    const auto& theme = session.theme;
    auto& list = *ImGui::GetWindowDrawList();
    list.AddRectFilled(map.origin, map.corner, theme.background);
    list.PushClipRect(map.origin, map.corner, true);
    draw_background(session, map);
    const auto inside = map.turned(map.turned(origin).x, map.turned(origin).y + ruler);
    list.PushClipRect(inside, map.corner, true);
    draw_patterns(session, map);
    if (drag_.kind == CanvasDrag::Kind::frame && drag_.moved) {
        const auto start = map.point(drag_.start.x, drag_.start.y);
        list.AddRectFilled({std::min(start.x, io.MousePos.x), std::min(start.y, io.MousePos.y)},
                           {std::max(start.x, io.MousePos.x), std::max(start.y, io.MousePos.y)},
                           theme.selection);
    }
    list.PopClipRect();

    // Lines across the whole timeline: the cursor, and where the song plays.
    const auto along = map.turned(origin).x;
    const auto across = map.turned(origin).y;
    const auto end = map.turned(map.corner);
    const auto draw_line = [&](double line, ImU32 color, float thickness) {
        const float place = map.turned(map.point(line, 0)).x;
        list.AddLine(map.turned(place, across), map.turned(place, end.y), color, thickness);
        return place;
    };
    const float cursor = draw_line(session.timeline_cursor, theme.cursor, 1.0F);
    const float head = 4 * unit;
    list.AddTriangleFilled(map.turned(cursor - head, across), map.turned(cursor, across + head * 2),
                           map.turned(cursor + head, across), theme.cursor);
    if (session.status().playing) {
        const auto line = static_cast<double>(session.status().line);
        const float place = draw_line(line, theme.playhead_line, 2.0F);
        if (session.follow && (place < along || place > end.x)) {
            scroll_x_ = static_cast<float>(line);
        }
    }
    list.PopClipRect();
}

void TimelineView::use_mouse(Session& session, const Mapping& map) {
    using Kind = CanvasDrag::Kind;
    const auto& io = ImGui::GetIO();
    const auto& look = session.timeline_look;
    const bool pulled = ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left);
    const double mouse_line = map.line_at(io.MousePos);
    const double mouse_y = map.row_at(io.MousePos);
    const bool in_ruler = map.in_ruler(io.MousePos);
    const auto step = io.KeyShift ? 1 : look.step();

    std::optional<std::size_t> under_mouse;
    for (std::size_t i = 0; i < session.project().patterns.size() && !in_ruler; ++i) {
        const auto* pattern = session.project().pattern_for_slot(i);
        const auto& slot = session.project().patterns[i];
        if (pattern != nullptr && mouse_line >= slot.x &&
            mouse_line < static_cast<double>(slot.x) + pattern->lines && mouse_y >= slot.y &&
            mouse_y < static_cast<double>(slot.y) + height_of(*pattern)) {
            under_mouse = i; // The last one is on top.
        }
    }
    const auto choose = [&](std::size_t slot) {
        shown_ = slot; // It is visible.
        if (session.patterns().contains(slot)) {
            session.select_patterns(session.patterns().slots(), slot);
        } else {
            session.select_pattern(slot);
        }
    };
    if (ImGui::IsItemActivated()) {
        const bool twice = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        drag_ = {};
        if (in_ruler) {
            session.seek(snapped_down(mouse_line, step));
            shown_cursor_ = session.timeline_cursor; // It is visible.
            if (twice) {
                session.play(session.timeline_cursor);
            }
        } else if (under_mouse && io.KeyCtrl) {
            shown_ = *under_mouse;
            session.toggle_pattern(*under_mouse);
            shown_ = session.pattern_slot;
        } else if (under_mouse) {
            choose(*under_mouse);
            const auto& slot = session.project().patterns[*under_mouse];
            drag_ = {
                Kind::objects,
                false,
                *under_mouse,
                {static_cast<float>(mouse_line - slot.x), static_cast<float>(mouse_y - slot.y)}};
        } else {
            drag_ = {session.navigating ? Kind::view : Kind::frame,
                     false,
                     0,
                     {static_cast<float>(mouse_line), static_cast<float>(mouse_y)}};
        }
        if (twice && !in_ruler && !io.KeyCtrl) {
            drag_ = {};
            if (under_mouse) {
                session.show_pattern_properties = true;
            } else {
                add_pattern(session, snapped_down(mouse_line, step),
                            snapped_down(mouse_y, look.rows));
                shown_ = session.pattern_slot;
            }
        }
    }
    drag_.moved = drag_.moved || pulled;
    if (pulled && drag_.kind == Kind::objects && session.pattern() != nullptr &&
        drag_.slot < session.project().patterns.size()) {
        session.edit(
            "Move the patterns",
            [&](core::Project& next) {
                // All keep their distance from the one that is held.
                const auto& slot = next.patterns[drag_.slot];
                const auto x = snapped(mouse_line - drag_.start.x, step);
                const auto y = snapped(mouse_y - drag_.start.y, look.rows);
                return core::move_patterns(next, session.patterns().slots(), difference(x, slot.x),
                                           difference(y, slot.y));
            },
            "drag-patterns");
    }
    if (ImGui::IsItemDeactivated()) {
        session.document().history().end_merge();
        if (drag_.kind == Kind::objects && !drag_.moved) {
            session.select_pattern(drag_.slot);
        } else if (drag_.kind == Kind::frame) {
            std::vector<std::size_t> slots;
            const auto& project = session.project();
            for (std::size_t i = 0; i < project.patterns.size() && drag_.moved; ++i) {
                const auto* pattern = project.pattern_for_slot(i);
                const auto& slot = project.patterns[i];
                if (pattern != nullptr && slot.x < std::max<double>(mouse_line, drag_.start.x) &&
                    static_cast<double>(slot.x) + pattern->lines >
                        std::min<double>(mouse_line, drag_.start.x) &&
                    slot.y < std::max<double>(mouse_y, drag_.start.y) &&
                    static_cast<double>(slot.y) + height_of(*pattern) >
                        std::min<double>(mouse_y, drag_.start.y)) {
                    slots.push_back(i);
                }
            }
            if (io.KeyCtrl) {
                const auto& before = session.patterns().slots();
                slots.insert(slots.end(), before.begin(), before.end());
            }
            // Something always stays selected.
            session.select_patterns(slots.empty() ? std::vector{session.pattern_slot} : slots);
            shown_ = session.pattern_slot;
        }
        drag_ = {};
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
        if (under_mouse) {
            choose(*under_mouse);
        }
        ImGui::SetWindowFocus();
        session.open_menu_here(Panel::timeline);
    }
}

void TimelineView::draw_background(const Session& session, const Mapping& map) const {
    const auto& theme = session.theme;
    const auto& project = session.project();
    auto& list = *ImGui::GetWindowDrawList();
    const auto from = map.turned(map.origin);
    const auto end = map.turned(map.corner);
    const auto place_of = [&](std::int64_t line) {
        return map.turned(map.point(static_cast<double>(line), 0)).x;
    };
    const auto draw_lines = [&](std::int64_t distance, ImU32 color, bool numbers) {
        const auto first = static_cast<std::int64_t>(std::floor(scroll_x_)) / distance - 1;
        for (std::int64_t i = first; place_of(i * distance) < end.x; ++i) {
            const float place = place_of(i * distance);
            list.AddLine(map.turned(place, from.y), map.turned(place, end.y), color);
            if (numbers) {
                const auto line = i * distance + session.look.first_line;
                list.AddText(
                    map.turned(place + 2, from.y + (map.vertical ? 2.0F : 0.0F)), theme.dim,
                    (session.look.hexadecimal ? std::format("{:X}", line) : std::format("{}", line))
                        .c_str());
            }
        }
    };
    const auto columns = session.timeline_look.columns;
    if (static_cast<float>(columns) * map.line >= 6 * map.unit) {
        draw_lines(columns, theme.stripe, false);
    }
    // Far enough apart for their numbers.
    std::int64_t distance = columns;
    while (static_cast<float>(distance) * map.line <
           ImGui::GetFontSize() * (map.vertical ? 2.0F : 4.0F)) {
        distance *= 2;
    }
    draw_lines(distance, theme.beat, true);
    list.AddLine(map.turned(from.x, from.y + map.ruler), map.turned(end.x, from.y + map.ruler),
                 theme.grid);
    if (session.timeline_look.repeat) { // Where the song goes on after its end: an open bracket.
        const auto song_end = core::song_end(project);
        const auto line =
            project.restart_line > 0 && project.restart_line < song_end ? project.restart_line : 0;
        const float place = place_of(line);
        const float size = map.ruler / 3;
        list.AddLine(map.turned(place, from.y), map.turned(place, from.y + map.ruler), theme.level,
                     2 * map.unit);
        for (const float across : {from.y + map.unit, from.y + map.ruler - map.unit}) {
            list.AddLine(map.turned(place, across), map.turned(place + size, across), theme.level,
                         2 * map.unit);
        }
    }
    if (project.has_supertracks()) {
        const auto first = static_cast<std::int64_t>(std::floor(scroll_y_ / normal_height));
        for (auto row = std::max<std::int64_t>(first, 0); row < core::PatternSlot::max_supertracks;
             ++row) {
            const float place = map.turned(map.point(0, static_cast<double>(row * row_units))).y;
            if (place >= end.y) {
                break;
            }
            if (place >= from.y + map.ruler) {
                list.AddLine(map.turned(from.x, place), map.turned(end.x, place), theme.grid);
                const auto corner = map.turned(from.x, place);
                list.AddText({corner.x + 2, corner.y + 2 * map.unit}, theme.dim,
                             std::format("{}", row).c_str());
            }
        }
    }
}

void TimelineView::draw_patterns(const Session& session, const Mapping& map) {
    constexpr float faint = 0.35F;    ///< For patterns that the song leaves out.
    constexpr int max_pixels = 30000; ///< Rectangles for all icons, which hostile songs overlap.
    const auto& theme = session.theme;
    const auto& project = session.project();
    const float unit = map.unit;
    const float text_height = ImGui::GetTextLineHeight();
    const bool any_solo = project.has_solo_pattern();
    const auto current =
        project.patterns.empty()
            ? 0
            : source_of(project, std::min(session.pattern_slot, project.patterns.size() - 1));
    auto& list = *ImGui::GetWindowDrawList();
    int pixels = 0;
    for (std::size_t i = 0; i < project.patterns.size(); ++i) {
        const auto* pattern = project.pattern_for_slot(i);
        if (pattern == nullptr) {
            continue;
        }
        const auto& slot = project.patterns[i];
        const auto from = map.point(slot.x, slot.y);
        const auto end = map.point(static_cast<double>(slot.x) + pattern->lines,
                                   static_cast<double>(slot.y) + height_of(*pattern));
        const ImVec2 to{std::max(end.x - 1, from.x + 2), std::max(end.y - 1, from.y + 2)};
        if (to.x < map.origin.x || from.x > map.corner.x || to.y < map.origin.y ||
            from.y > map.corner.y) {
            continue;
        }
        const ImVec2 size{to.x - from.x, to.y - from.y};
        const auto source = source_of(project, i);
        const float strength = slot.heard(any_solo) ? 1.0F : faint;
        const auto shade = [&](ImU32 color) { return with_alpha(color, strength); };
        const bool own_colors = has_colors(*pattern);
        const auto fill = own_colors          ? color_of(pattern->background)
                          : source == current ? theme.same_pattern
                                              : theme.pattern;
        const auto ink = own_colors ? text_on(theme, fill) : theme.text;
        list.AddRectFilled(from, to, shade(fill), 3 * unit);
        list.AddRect(from, to, theme.background, 3 * unit); // Or those that overlap look like one.

        // The icon, and the text beside it, or below it if there is more space.
        const float side = std::min({size.x, size.y, normal_height * unit}) - 4 * unit;
        const bool with_icon = pattern->icon.has_value() &&
                               (pattern->appearance & core::Pattern::flag_no_icon) == 0 &&
                               side >= 8 && pixels < max_pixels;
        ImVec2 text{from.x + 4 * unit, from.y + 2 * unit};
        if (with_icon) {
            pixels += draw_icon_pixels(
                list, *pattern->icon, {from.x + 2 * unit, from.y + 2 * unit}, side,
                shade(own_colors ? color_of(pattern->foreground) : with_alpha(theme.text, 0.7F)));
            if (size.x >= side + 4 * text_height || size.y < side + 2 * text_height) {
                text.x += side + 2 * unit;
            } else {
                text.y += side + 2 * unit;
            }
        }
        const float room = to.x - text.x - 2 * unit;
        const auto write = [&](const std::string& what, ImU32 color) {
            if (room > 0 && text.y + text_height <= to.y + 2 * unit) {
                draw_text(list, text, shade(color), what, room);
                text.y += text_height;
            }
        };
        const bool muted = (slot.flags & core::PatternSlot::flag_mute) != 0;
        const bool solo = (slot.flags & core::PatternSlot::flag_solo) != 0;
        write(pattern->name.empty() ? std::format("Pattern {}", source) : pattern->name, ink);
        write(std::format("{}{}{}", muted ? "mute " : "", solo ? "solo " : "",
                          source != i ? "clone" : ""),
              own_colors ? with_alpha(ink, 0.7F) : theme.dim);
        if (own_colors && source == current) { // The colour can't tell which belong together.
            list.AddRectFilled({from.x, to.y - 3 * unit}, to, with_alpha(theme.cursor, 0.6F));
        }
        if (session.patterns().contains(i)) {
            if (session.patterns().slots().size() > 1) {
                list.AddRectFilled(from, to, theme.selection, 3 * unit);
            }
            list.AddRect(from, to, theme.cursor, 3 * unit,
                         i == session.pattern_slot && session.focused == Panel::timeline
                             ? 2.5F * unit
                             : 1.0F);
        }
    }
}

void TimelineView::add_pattern(Session& session, std::int32_t x, std::int32_t y) {
    const auto* pattern = session.pattern();
    std::optional<std::size_t> added;
    session.edit("New pattern", [&](core::Project& next) {
        auto made =
            core::make_pattern(pattern ? pattern->tracks : 4, pattern ? pattern->lines : 32);
        made.icon = core::make_icon(session.random_seed++);
        added = core::add_pattern(next, std::move(made), x, y);
        return added.has_value();
    });
    if (added) {
        session.select_pattern(*added);
    }
}

void TimelineView::paste(Session& session) {
    const auto& copied = session.pattern_clipboard.patterns;
    if (copied.empty()) {
        return;
    }
    // After what is selected, with the first one in the row of the current one.
    const auto& project = session.project();
    std::int64_t from = std::numeric_limits<std::int32_t>::max();
    std::int64_t top = from;
    for (const auto& slot : copied) {
        from = std::min<std::int64_t>(from, slot.x);
        top = std::min<std::int64_t>(top, slot.y);
    }
    std::int64_t to = session.pattern() == nullptr ? core::song_end(project) : -farthest;
    for (const auto slot : session.patterns().slots()) {
        to = std::max(to, std::int64_t{project.patterns[slot].x} +
                              project.pattern_for_slot(slot)->lines);
    }
    const auto row = session.pattern() == nullptr ? 0 : project.patterns[session.pattern_slot].y;
    const auto distance = [](std::int64_t value) {
        return static_cast<std::int32_t>(std::clamp<std::int64_t>(
            value, -2 * std::int64_t{farthest}, 2 * std::int64_t{farthest}));
    };
    std::vector<std::size_t> added;
    session.edit("Paste patterns", [&](core::Project& next) {
        added = core::paste_patterns(next, session.pattern_clipboard, distance(to - from),
                                     distance(row - top));
        return !added.empty();
    });
    if (!added.empty()) {
        session.select_patterns(std::move(added));
    }
}

void TimelineView::perform(Session& session, Action action) {
    const auto& project = session.project();
    const auto selected = session.pattern_slot;
    const auto* pattern = session.pattern();
    const auto slots = session.patterns().slots();
    // Copies go behind what is selected.
    std::int64_t begin = std::numeric_limits<std::int32_t>::max();
    std::int64_t end = std::numeric_limits<std::int32_t>::min();
    for (const auto slot : slots) {
        const std::int64_t x = project.patterns[slot].x;
        begin = std::min(begin, x);
        end = std::max(end, x + project.pattern_for_slot(slot)->lines);
    }
    const auto length =
        static_cast<std::int32_t>(std::clamp<std::int64_t>(end - begin, 0, farthest));
    std::vector<std::size_t> added;
    switch (action) {
    case Action::add_pattern:
        add_pattern(session,
                    static_cast<std::int32_t>(std::clamp<std::int64_t>(
                        pattern ? end : core::song_end(project), -farthest, farthest)),
                    pattern ? project.patterns[selected].y : 0);
        break;
    case Action::clone_pattern:
        session.edit("Clone", [&](core::Project& next) {
            added = core::clone_patterns(next, slots, length, 0);
            return !added.empty();
        });
        break;
    case Action::duplicate_pattern:
        session.edit("Duplicate", [&](core::Project& next) {
            added = core::clone_patterns(next, slots, length, 0);
            return core::detach_clones(next, added);
        });
        break;
    case Action::detach_pattern:
        session.edit("Make clones independent",
                     [&](core::Project& next) { return core::detach_clones(next, slots); });
        break;
    case Action::cut:
    case Action::copy:
        if (pattern != nullptr) {
            session.pattern_clipboard = core::copy_patterns(project, slots);
        }
        if (action == Action::copy) {
            break;
        }
        [[fallthrough]];
    case Action::delete_pattern:
        if (session.edit(action == Action::cut ? "Cut patterns" : "Delete patterns",
                         [&](core::Project& next) { return core::remove_patterns(next, slots); })) {
            // Select a neighbour, so that several can be deleted in a row.
            for (std::size_t distance = 1; distance <= project.patterns.size(); ++distance) {
                for (const auto slot : {selected - distance, selected + distance}) {
                    if (session.pattern() == nullptr &&
                        session.project().pattern_for_slot(slot) != nullptr) {
                        session.select_pattern(slot);
                    }
                }
            }
        }
        break;
    case Action::paste:
        paste(session);
        break;
    case Action::select_all: {
        std::vector<std::size_t> all;
        for (std::size_t i = 0; i < project.patterns.size(); ++i) {
            if (project.pattern_for_slot(i) != nullptr) {
                all.push_back(i);
            }
        }
        if (!all.empty()) {
            session.select_patterns(std::move(all));
        }
        break;
    }
    case Action::toggle_supertracks:
        session.edit(
            project.has_supertracks() ? "Turn supertracks off" : "Turn supertracks on",
            [](core::Project& next) { core::set_supertracks(next, !next.has_supertracks()); });
        break;
    case Action::toggle_keep_notes:
        if (pattern != nullptr && project.has_supertracks()) {
            const bool on = (pattern->appearance & core::Pattern::flag_keep_notes) == 0;
            session.edit(on ? "Keep the pattern's notes" : "End the pattern's notes",
                         [&](core::Project& next) {
                             for (const auto slot : slots) {
                                 core::set_keep_notes(next, slot, on);
                             }
                         });
        }
        break;
    case Action::slice_timeline: {
        const auto line = std::int64_t{session.timeline_cursor};
        const bool heard = std::ranges::any_of(slots, [&](std::size_t slot) {
            const auto place = line - project.patterns[slot].x;
            return place > 0 && place < project.pattern_for_slot(slot)->lines &&
                   core::slice_is_heard(project, slot, static_cast<std::uint32_t>(place));
        });
        session.edit("Split patterns", [&](core::Project& next) {
            added = core::slice_patterns(next, slots, line);
            return !added.empty();
        });
        if (added.empty()) {
            session.message = "The cursor of the timeline is in none of the selected patterns";
        } else if (heard) {
            session.message = slice_warning;
        }
        break;
    }
    case Action::mute_pattern:
    case Action::solo_pattern: {
        const bool mute = action == Action::mute_pattern;
        const auto flag = mute ? core::PatternSlot::flag_mute : core::PatternSlot::flag_solo;
        const bool on = !std::ranges::all_of(
            slots, [&](std::size_t slot) { return (project.patterns[slot].flags & flag) != 0; });
        session.edit(
            mute ? (on ? "Mute patterns" : "Unmute patterns")
                 : (on ? "Solo patterns" : "End the solo of patterns"),
            [&](core::Project& next) { return core::set_pattern_flag(next, slots, flag, on); });
        break;
    }
    case Action::unmute_patterns:
        session.edit("Unmute all patterns", core::unmute_patterns);
        break;
    case Action::set_restart:
        session.edit("Change where the song repeats",
                     [&](core::Project& next) { next.restart_line = session.timeline_cursor; });
        session.message = std::format(
            "The song repeats from line {}{}", session.timeline_cursor + session.look.first_line,
            session.timeline_look.repeat ? "" : ", once repeating is turned on");
        break;
    case Action::toggle_snap:
        session.timeline_look.snap = !session.timeline_look.snap;
        break;
    case Action::toggle_vertical:
        session.timeline_look.vertical = !session.timeline_look.vertical;
        break;
    default:
        break;
    }
    if (!added.empty() && session.project().pattern_for_slot(added.front()) != nullptr) {
        session.select_patterns(std::move(added));
    }
}

} // namespace tracker::app
