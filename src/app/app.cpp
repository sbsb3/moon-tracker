#include "app/app.h"

#include "app/help.h"
#include "app/icons.h"
#include "app/notices.h"
#include "app/widgets.h"
#include "editor/brush.h"
#include "editor/merge.h"
#include "editor/midi_export.h"
#include "editor/song_import.h"
#include "editor/time_grid.h"
#include "formats/file_io.h"
#include "formats/json.h"
#include "formats/project_file.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <format>
#include <system_error>
#include <type_traits>
#include <utility>

namespace tracker::app {

namespace {

constexpr const char* song_extension = ".tracker";
constexpr const char* module_extension = ".trackermodule";
constexpr const char* brush_extension = ".trackerbrush";
constexpr const char* unsaved_dialog = "Unsaved changes";
constexpr const char* new_dialog = "New song";
constexpr const char* report_dialog = "Report";
constexpr const char* path_dialog = "Choose a file";
constexpr const char* export_dialog = "Export as WAV";
constexpr const char* settings_dialog = "Settings";
constexpr const char* module_dialog = "Module properties";
constexpr const char* midi_dialog = "MIDI controller";
constexpr const char* recovery_dialog = "Recover a song";
constexpr const char* properties_dialog = "Song properties";
constexpr const char* pattern_dialog = "Pattern properties";
constexpr const char* quit_dialog = "Quit";
constexpr const char* help_dialog = "Help";
constexpr const char* about_dialog = "About this program";
constexpr const char* reset_dialog = "Reset the settings";
constexpr const char* theme_extension = ".trackertheme";

static_assert(std::is_same_v<PackedColor, ImU32> && rgb(1, 2, 3, 4) == IM_COL32(1, 2, 3, 4));

std::optional<Icon> icon_of(Action action) {
    switch (action) {
    case Action::undo:
        return Icon::undo;
    case Action::redo:
        return Icon::redo;
    case Action::play_from_cursor:
        return Icon::play;
    case Action::play_song:
        return Icon::play_from_start;
    case Action::play_pattern:
        return Icon::play_pattern;
    case Action::stop:
        return Icon::stop;
    case Action::record:
        return Icon::record;
    case Action::cut:
        return Icon::cut;
    case Action::copy:
        return Icon::copy;
    case Action::paste:
        return Icon::paste;
    case Action::duplicate_block:
    case Action::duplicate_pattern:
    case Action::duplicate_module:
        return Icon::duplicate;
    case Action::open_menu:
        return Icon::main_menu;
    default:
        return std::nullopt;
    }
}

std::filesystem::path with_extension(std::filesystem::path path, const char* extension) {
    if (!path.empty() && !path.has_extension()) {
        path += extension;
    }
    return path;
}

/// Whether buttons and sliders use this chord themselves.
bool is_for_widgets(ImGuiKeyChord chord) {
    constexpr std::array keys{ImGuiKey_Space,    ImGuiKey_Enter,     ImGuiKey_Escape,
                              ImGuiKey_Tab,      ImGuiKey_LeftArrow, ImGuiKey_RightArrow,
                              ImGuiKey_UpArrow,  ImGuiKey_DownArrow, ImGuiKey_PageUp,
                              ImGuiKey_PageDown, ImGuiKey_Home,      ImGuiKey_End};
    return (chord & (ImGuiMod_Ctrl | ImGuiMod_Alt)) == 0 &&
           std::ranges::find(keys, static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_)) != keys.end();
}

/// Whether a text field uses this chord itself.
bool is_for_text(ImGuiKeyChord chord) {
    const auto key = chord & ~ImGuiMod_Mask_;
    if (key >= ImGuiKey_F1 && key <= ImGuiKey_F24) {
        return false;
    }
    constexpr std::array editing{ImGuiKey_A, ImGuiKey_C, ImGuiKey_V,
                                 ImGuiKey_X, ImGuiKey_Y, ImGuiKey_Z};
    const bool letter = key >= ImGuiKey_A && key <= ImGuiKey_Z;
    return (chord & ImGuiMod_Ctrl) == 0 || !letter ||
           std::ranges::find(editing, static_cast<ImGuiKey>(key)) != editing.end();
}

/// The time of day.
std::string clock_text(bool with_seconds = false) {
    const auto now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    const bool known = localtime_s(&local, &now) == 0;
#else
    const bool known = localtime_r(&now, &local) != nullptr;
#endif
    if (!known) {
        return {};
    }
    auto shown = std::format("{:02}:{:02}", local.tm_hour, local.tm_min);
    return with_seconds ? shown + std::format(":{:02}", local.tm_sec) : shown;
}

/// Half as much padding as in a dialog.
ImVec2 panel_padding() {
    // Not the current style, which may be that of a panel already.
    const float padding = ImGui::GetFontSize() / 4;
    return {padding, padding};
}

LayoutPreset preset_for(Action action) {
    return static_cast<LayoutPreset>(static_cast<int>(action) -
                                     static_cast<int>(Action::layout_all));
}
static_assert(static_cast<int>(Action::layout_modules) - static_cast<int>(Action::layout_all) ==
              static_cast<int>(LayoutPreset::modules));

} // namespace

void track_focus(Session& session, Panel panel) {
    session.contents[static_cast<std::size_t>(panel)] = {ImGui::GetCursorScreenPos(),
                                                         ImGui::GetContentRegionAvail()};
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows)) {
        session.focused = panel;
    } else if (session.focused == panel) {
        session.focused = Panel::none;
    }
}

bool has_keys(const Session& session) {
    return !session.popup_open && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup);
}

void take_focus(Session& session, Panel panel) {
    if (session.focus_request == panel && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) {
        ImGui::SetNextWindowFocus();
        session.focus_request = Panel::none;
    }
}

float least_panel_height() {
    return std::ceil(ImGui::GetTextLineHeightWithSpacing() * 2 + panel_padding().y * 2 + 3);
}

bool has_header(ImVec2 size) {
    return size.y >= least_panel_height() + ImGui::GetFrameHeightWithSpacing();
}

void begin_header(Session& session, Panel panel, const char* title) {
    // Shortcuts open the menus too, so the arrow keys leave the buttons out.
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    const float left = ImGui::GetCursorPosX();
    ImGui::SetCursorPosX(
        left + std::max(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight(), 0.0F));
    if (icon_button("panel menu", Icon::menu)) {
        session.menu_request = panel;
    }
    ImGui::SetItemTooltip("Menu of this panel");
    ImGui::SameLine(left);
    if (panel == Panel::pattern) {
        if (icon_button("main menu", Icon::main_menu)) {
            session.menu_request = Panel::none;
        }
        ImGui::SetItemTooltip("Main menu");
        ImGui::SameLine();
    }
    ImGui::PopItemFlag();
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text,
                          session.focused == panel ? session.theme.cursor : session.theme.dim);
    ImGui::TextUnformatted(title);
    ImGui::PopStyleColor();
}

void mode_button(Session& session) {
    if (!header_fits(ImGui::GetFrameHeight())) {
        return;
    }
    if (icon_button("mode", session.navigating ? Icon::navigate : Icon::select)) {
        session.navigating = !session.navigating;
    }
    ImGui::SetItemTooltip("%s", session.navigating
                                    ? "Dragging moves the view. Click to select by dragging."
                                    : "Dragging selects. Click to move the view by dragging.\n"
                                      "The middle mouse button always moves it.");
}

bool header_fits(float width) {
    return fits(width + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x);
}

App::App(Platform& platform, std::filesystem::path folder)
    : platform_(platform), folder_(std::move(folder)),
      settings_(load_settings(folder_ / "settings.json")), session_(platform, settings_.sound),
      autosave_(folder_ / "autosave"), leftovers_(autosave_.leftovers()),
      ask_recovery_(!leftovers_.empty()) {
    use_settings();
    refocus();
}

App::~App() = default;

void App::use_settings() {
    session_.look = settings_.pattern;
    session_.module_look = settings_.modules;
    session_.timeline_look = settings_.timeline;
    session_.record = settings_.record;
    session_.theme = settings_.theme.current();
    autosave_.set_interval(std::chrono::seconds(settings_.files.autosave_seconds));
    for (std::size_t i = 0; i < toolbar_count; ++i) {
        toolbars_.at(i) = parse_toolbar(settings_.toolbars.texts.at(i));
    }
}

void App::store_settings() {
    theme_changed_ = false;
    if (auto error = save_settings(settings_, folder_ / "settings.json"); !error.empty()) {
        session_.message = "Settings: " + error;
    }
}

void App::keep_window(std::int32_t width, std::int32_t height, bool maximized) {
    auto window = settings_.window;
    window.maximized = maximized;
    if (!maximized) {
        window.set_size(width, height);
    }
    if (window != settings_.window) {
        settings_.window = window;
        store_settings();
    }
}

void App::add_to_log(const std::string& line) {
    constexpr std::size_t longest = 500;
    log_.push_back(clock_text(true) + "  " + line);
    if (log_.size() > longest) {
        log_.pop_front();
    }
}

void App::update_log() {
    if (session_.message != logged_message_) {
        logged_message_ = session_.message;
        if (!logged_message_.empty()) {
            add_to_log(logged_message_);
        }
    }
    if (session_.sound_status() != logged_sound_) {
        logged_sound_ = session_.sound_status();
        add_to_log("Sound: " + logged_sound_);
    }
}

std::string App::window_title() const {
    const auto& document = const_cast<Session&>(session_).document();
    const auto place = session_.place();
    return document.title() + (document.modified() ? " *" : "") +
           (place.empty() ? place : " > " + place);
}

void App::apply_style(float display_scale) {
    ImGuiStyle style;
    const auto& theme = session_.theme;
    // For what the theme leaves open. The one that suits the text is text_on()'s way round.
    if (text_on(Theme{}, theme.window) == Theme{}.text) {
        ImGui::StyleColorsDark(&style);
    } else {
        ImGui::StyleColorsLight(&style);
    }
    style.WindowRounding = 0;
    style.ChildRounding = 3;
    style.FrameRounding = 3;
    style.PopupRounding = 4;
    style.GrabRounding = 3;
    style.WindowPadding = {8, 8};
    auto* const palette = style.Colors;
    for (const auto& [index, color] :
         {std::pair{ImGuiCol_WindowBg, theme.window}, std::pair{ImGuiCol_ChildBg, theme.panel},
          std::pair{ImGuiCol_PopupBg, theme.popup}, std::pair{ImGuiCol_FrameBg, theme.field},
          std::pair{ImGuiCol_Button, theme.button}, std::pair{ImGuiCol_Text, theme.text},
          std::pair{ImGuiCol_TextDisabled, with_alpha(theme.text, 0.55F)},
          std::pair{ImGuiCol_Border, theme.border}, std::pair{ImGuiCol_NavCursor, theme.cursor}}) {
        palette[index] = ImGui::ColorConvertU32ToFloat4(color);
    }
    style.ScaleAllSizes(display_scale * settings_.scale);
    style.FontSizeBase = 15.0F;
    style.FontScaleDpi = display_scale;
    style.FontScaleMain = settings_.scale;
    ImGui::GetStyle() = style;
    ImGui::GetIO().MouseDoubleClickTime =
        static_cast<float>(settings_.window.double_click) / 1000.0F;
}

void App::frame() {
    session_.update();
    // Escape may have closed it just now, and isn't for the panels then.
    session_.popup_open = popup_was_open_ || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup);
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !session_.popup_open &&
        session_.focused != Panel::controllers) {
        // Dear ImGui has just left the panel because of this key, or nothing had the focus.
        if (session_.focused == Panel::none) {
            refocus();
        } else {
            session_.focus_request = session_.focused;
        }
    }
    auto& document = session_.document();
    if (auto error = autosave_.update(document.history().project(), document.history().version(),
                                      document.modified());
        !error.empty()) {
        session_.message = "Autosave: " + error;
    }
    if (export_ && export_->finished()) {
        const auto& files = export_->files();
        session_.message = !export_->error().empty() ? "Export: " + export_->error()
                           : files.size() == 1
                               ? "Exported " + editor::to_utf8(files.front().path.filename())
                               : std::format("Exported {} files", files.size());
        export_.reset();
    }

    if (session_.focused != Panel::none) {
        last_focused_ = session_.focused;
    }
    const auto* viewport = ImGui::GetMainViewport();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::Begin("main", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar(2);
    draw_panels();
    draw_floating_toolbar();
    draw_menu();
    handle_shortcuts();
    draw_dialogs();
    if (session_.look != settings_.pattern || session_.module_look != settings_.modules ||
        session_.timeline_look != settings_.timeline || session_.record != settings_.record) {
        settings_.pattern = session_.look;
        settings_.modules = session_.module_look;
        settings_.timeline = session_.timeline_look;
        settings_.record = session_.record;
        store_settings();
    }
    if (theme_changed_ && !ImGui::IsAnyItemActive()) { // Not all the time while a colour moves.
        store_settings();
    }
    ImGui::End();
    update_log();
    popup_was_open_ = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup);
}

void App::menu_item(Action action, bool enabled, bool checked) {
    const auto shortcut = settings_.shortcuts.text(action);
    if (ImGui::MenuItem(info(action).label, shortcut.c_str(), checked, enabled)) {
        perform(action);
    }
}

void App::draw_menu() {
    constexpr const char* popup = "menu";
    if (session_.menu_request && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) {
        menu_ = *session_.menu_request;
        menu_position_ = session_.menu_position;
        menu_size_ = {};
        ImGui::OpenPopup(popup);
    }
    session_.menu_request.reset();
    session_.menu_position.reset();
    if (ImGui::IsPopupOpen(popup)) {
        // Below the button, but inside the window.
        const auto& place = places_[static_cast<std::size_t>(menu_)];
        const float height = ImGui::GetFrameHeight();
        const float x = menu_position_         ? menu_position_->x
                        : menu_ == Panel::none ? place.position.x
                                               : place.position.x + place.size.x - menu_size_.x;
        const float y = menu_position_ ? menu_position_->y : place.position.y + height;
        const auto screen = ImGui::GetIO().DisplaySize;
        const auto inside = [](float position, float size, float limit) {
            return std::max(std::min(position, limit - size), 0.0F);
        };
        ImGui::SetNextWindowPos(
            {inside(x, menu_size_.x, screen.x), inside(y, menu_size_.y, screen.y)});
        ImGui::SetNextWindowSizeConstraints({0, 0}, screen);
    }
    if (!ImGui::BeginPopup(popup)) {
        return;
    }
    if (ImGui::IsWindowAppearing()) {
        ImGui::SetNavCursorVisible(true);
    }
    menu_size_ = ImGui::GetWindowSize();
    if (menu_ == Panel::none) {
        draw_main_menu();
    } else {
        draw_panel_menu(menu_);
    }
    ImGui::EndPopup();
}

void App::draw_main_menu() {
    const auto& history = session_.document().history();
    menu_item(Action::new_song);
    menu_item(Action::open_song);
    if (ImGui::BeginMenu("Open recent", !settings_.recent.empty())) {
        std::optional<std::filesystem::path> chosen;
        for (std::size_t i = 0; i < settings_.recent.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::MenuItem(editor::to_utf8(settings_.recent[i]).c_str())) {
                chosen = settings_.recent[i];
            }
            ImGui::PopID();
        }
        ImGui::EndMenu();
        if (chosen) {
            request_open(*chosen);
        }
    }
    menu_item(Action::save_song);
    menu_item(Action::save_song_as);
    menu_item(Action::save_backup);
    if (ImGui::BeginMenu("Template")) {
        draw_template_items();
        ImGui::EndMenu();
    }
    menu_item(Action::merge_song);
    menu_item(Action::export_song, !export_);
    menu_item(Action::export_midi);
    menu_item(Action::song_properties);
    menu_item(Action::close_song_inside, session_.depth() > 0);
    ImGui::Separator();
    for (const auto action : {Action::undo, Action::redo}) {
        const auto* name = action == Action::undo ? history.undo_name() : history.redo_name();
        const auto label =
            std::format("{}{}{}", info(action).label, name ? ": " : "", name ? *name : "");
        if (ImGui::MenuItem(label.c_str(), settings_.shortcuts.text(action).c_str(), false,
                            name != nullptr)) {
            perform(action);
        }
    }
    ImGui::Separator();
    if (ImGui::BeginMenu("Play")) {
        menu_item(Action::play_song);
        menu_item(Action::play_from_cursor);
        menu_item(Action::play_pattern, session_.pattern() != nullptr,
                  session_.status().playing && session_.status().pattern.has_value());
        menu_item(Action::stop);
        menu_item(Action::go_to_start);
        menu_item(Action::toggle_repeat, true, session_.timeline_look.repeat);
        menu_item(Action::toggle_follow, true, session_.follow);
        ImGui::Separator();
        menu_item(Action::record, true, session_.recording());
        if (ImGui::BeginMenu("Recording")) {
            draw_record_settings();
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
    for (const auto& [name, panel] :
         {std::pair{"Pattern", Panel::pattern}, std::pair{"Keyboard", Panel::keyboard},
          std::pair{"Modules", Panel::modules}, std::pair{"Timeline", Panel::timeline}}) {
        if (ImGui::BeginMenu(name)) {
            draw_panel_menu(panel);
            ImGui::EndMenu();
        }
    }
    draw_layout_menu();
    menu_item(Action::floating_toolbar, true, settings_.toolbars.floating);
    menu_item(Action::theremin, session_.module != 0);
    ImGui::Separator();
    menu_item(Action::help);
    if (ImGui::MenuItem("About...")) {
        show_about_ = true;
    }
    if (ImGui::MenuItem("Settings...")) {
        show_settings_ = true;
    }
    menu_item(Action::quit);
}

void App::draw_record_settings() {
    auto& record = session_.record;
    ImGui::Checkbox("Metronome", &record.metronome);
    ImGui::SetItemTooltip("Clicks on the beats while something is recorded");
    ImGui::Checkbox("Fit the pattern to the grid", &record.options.fit_to_grid);
    ImGui::SetItemTooltip("It begins at a multiple of 32 lines, and is as long as another");
    ImGui::Checkbox("Move notes to the nearest line", &record.options.quantize_notes);
    ImGui::Checkbox("Move controllers to the nearest line", &record.options.quantize_controllers);
    ImGui::SetItemTooltip("Otherwise a delay effect keeps the time between two lines. Lines alone "
                          "need fewer tracks.");
}

void App::draw_layout_menu() {
    if (!ImGui::BeginMenu("Layout")) {
        return;
    }
    for (int i = 0; i < static_cast<int>(LayoutPreset::count); ++i) {
        const auto action = static_cast<Action>(static_cast<int>(Action::layout_all) + i);
        menu_item(action, true, preset_of(settings_.layout) == static_cast<LayoutPreset>(i));
    }
    menu_item(Action::next_layout);
    menu_item(Action::previous_layout);
    ImGui::Separator();
    for (const auto action : {Action::focus_pattern, Action::focus_timeline, Action::focus_modules,
                              Action::focus_controllers}) {
        menu_item(action);
    }
    ImGui::Separator();
    menu_item(Action::larger);
    menu_item(Action::smaller);
    menu_item(Action::show_keyboard, true, settings_.keyboard);
    ImGui::EndMenu();
}

void App::draw_actions(Context context) {
    const auto* const pattern = session_.pattern();
    const bool shared = session_.project().has_supertracks();
    for (std::size_t i = 0; i < action_count; ++i) {
        const auto action = static_cast<Action>(i);
        if (info(action).context != context) {
            continue;
        }
        if (action == Action::toggle_supertracks) {
            menu_item(action, true, shared);
        } else if (action == Action::toggle_keep_notes) {
            menu_item(action, pattern != nullptr && shared,
                      pattern != nullptr &&
                          (pattern->appearance & core::Pattern::flag_keep_notes) != 0);
        } else if (action == Action::toggle_snap) {
            menu_item(action, true, session_.timeline_look.snap);
        } else if (action == Action::toggle_vertical) {
            menu_item(action, true, session_.timeline_look.vertical);
        } else if (action == Action::mute_pattern || action == Action::solo_pattern) {
            const auto flag = action == Action::mute_pattern ? core::PatternSlot::flag_mute
                                                             : core::PatternSlot::flag_solo;
            menu_item(action, pattern != nullptr,
                      pattern != nullptr &&
                          (session_.project().patterns[session_.pattern_slot].flags & flag) != 0);
        } else if (action == Action::set_restart || action == Action::unmute_patterns) {
            menu_item(action);
        } else if (action == Action::toggle_linking) {
            menu_item(action, true, session_.linking);
        } else if (action == Action::open_song_inside) {
            const auto* const module = session_.selected_module();
            menu_item(action, module != nullptr && module->type == core::metamodule::type);
        } else if (context == Context::modules) {
            const bool general = action == Action::add_module || action == Action::unmute_modules ||
                                 action == Action::find_module || action == Action::larger_module ||
                                 action == Action::smaller_module ||
                                 action == Action::module_properties ||
                                 action == Action::load_module;
            menu_item(action, session_.module != 0 || general);
        } else {
            menu_item(action, pattern != nullptr || action == Action::add_pattern);
        }
    }
}

void App::draw_selection_actions(Panel panel) {
    ImGui::Separator();
    const bool copied = panel == Panel::timeline  ? !session_.pattern_clipboard.patterns.empty()
                        : panel == Panel::modules ? !session_.module_clipboard.modules.empty()
                                                  : !session_.clipboard.events.empty();
    for (const auto action : {Action::cut, Action::copy, Action::paste, Action::select_all}) {
        if (ImGui::MenuItem(info(action).label, settings_.shortcuts.text(action).c_str(), false,
                            action != Action::paste || copied)) {
            perform_selection(action, panel);
        }
    }
}

void App::perform_selection(Action action, Panel panel) {
    if (panel == Panel::timeline) {
        timeline_view_.perform(session_, action);
    } else if (panel == Panel::modules) {
        graph_view_.perform(session_, action);
    } else {
        pattern_view_.perform(session_, action);
    }
}

void App::draw_pattern_menu() {
    const bool enabled = session_.pattern() != nullptr;
    const auto items = [&](std::initializer_list<Action> actions) {
        for (const auto action : actions) {
            menu_item(action, enabled);
        }
    };
    if (ImGui::BeginMenu("Insert")) {
        items({Action::note_off, Action::set_pitch, Action::previous_track, Action::stop_module,
               Action::insert_line, Action::delete_line});
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Select")) {
        items({Action::select_track, Action::select_column, Action::select_begin,
               Action::select_end});
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Block")) {
        items({Action::duplicate_block, Action::paste_and_mix, Action::place_evenly,
               Action::reverse_block, Action::replace_values, Action::set_effect});
        ImGui::Separator();
        items({Action::interpolate, Action::interpolate_velocity, Action::interpolator});
        ImGui::Separator();
        items({Action::transpose_up, Action::transpose_down, Action::transpose_octave_up,
               Action::transpose_octave_down, Action::transpose});
        ImGui::Separator();
        items({Action::shift_up, Action::shift_down, Action::shift_lines});
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Whole pattern")) {
        items({Action::shrink_pattern, Action::expand_pattern, Action::slice_pattern,
               Action::clear_pattern, Action::pattern_properties});
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        menu_item(Action::toggle_controls, enabled, session_.look.controls);
        menu_item(Action::toggle_hexadecimal, enabled, session_.look.hexadecimal);
        items(
            {Action::larger_pattern, Action::smaller_pattern, Action::step_up, Action::step_down});
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Brush")) {
        draw_brush_menu();
        ImGui::EndMenu();
    }
    menu_item(Action::draw_tools, enabled, session_.draw_tool != DrawTool::none);
}

void App::draw_brush_menu() {
    const bool enabled = session_.pattern() != nullptr;
    const bool filled = !session_.brush.empty();
    menu_item(Action::play_brush, enabled && filled);
    menu_item(Action::paste_brush, enabled && filled);
    menu_item(Action::copy_to_brush, enabled);
    ImGui::Separator();
    for (const auto action :
         {Action::play_note, Action::play_note_next, Action::play_line, Action::play_line_next}) {
        menu_item(action, enabled);
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Open a brush...")) {
        open_brush();
    }
    if (ImGui::MenuItem("Save the brush as...", nullptr, false, filled)) {
        save_brush();
    }
}

void App::draw_panel_menu(Panel panel) {
    switch (panel) {
    case Panel::pattern:
        draw_pattern_menu();
        draw_selection_actions(panel);
        ImGui::Separator();
        menu_item(Action::toggle_edit, true, session_.writing);
        menu_item(Action::toggle_navigation, true, session_.navigating);
        ImGui::Separator();
        PatternView::draw_settings(session_);
        break;
    case Panel::timeline:
        draw_actions(Context::timeline);
        draw_selection_actions(panel);
        ImGui::Separator();
        menu_item(Action::pattern_to_timeline, session_.pattern() != nullptr);
        menu_item(Action::timeline_to_pattern);
        menu_item(Action::toggle_navigation, true, session_.navigating);
        timeline_view_.draw_settings(session_);
        break;
    case Panel::modules:
        draw_actions(Context::modules);
        draw_selection_actions(panel);
        ImGui::Separator();
        if (ImGui::BeginMenu("Go to")) {
            for (const auto action :
                 {Action::module_left, Action::module_right, Action::module_up, Action::module_down,
                  Action::next_module, Action::previous_module, Action::next_synth,
                  Action::previous_synth}) {
                menu_item(action);
            }
            ImGui::EndMenu();
        }
        menu_item(Action::toggle_navigation, true, session_.navigating);
        if (ImGui::MenuItem("Show all")) {
            graph_view_.show_all();
        }
        graph_view_.draw_settings(session_);
        break;
    case Panel::controllers:
        module_view_.draw_menu(session_);
        for (const auto action : {Action::mute_module, Action::solo_module, Action::bypass_module,
                                  Action::randomize_module, Action::write_controllers}) {
            menu_item(action, session_.module != 0);
        }
        menu_item(Action::focus_modules);
        break;
    case Panel::keyboard:
        menu_item(Action::octave_up);
        menu_item(Action::octave_down);
        if (ImGui::BeginMenu("Octave")) {
            for (int i = 0; i <= 8; ++i) {
                menu_item(static_cast<Action>(static_cast<int>(Action::octave_0) + i), true,
                          session_.octave == i);
            }
            ImGui::EndMenu();
        }
        ImGui::SeparatorText("Brush");
        draw_brush_menu();
        ImGui::Separator();
        menu_item(Action::larger_keyboard, settings_.keyboard_size < Settings::max_keyboard_size);
        menu_item(Action::smaller_keyboard, settings_.keyboard_size > 1);
        menu_item(Action::show_keyboard, true, settings_.keyboard);
        break;
    default:
        break;
    }
}

void App::resize_keyboard(std::int32_t steps) {
    settings_.set_keyboard_size(std::int64_t{settings_.keyboard_size} + steps);
    settings_.keyboard = true;
    store_settings();
}

void App::set_layout(const Arrangement& layout) {
    settings_.layout = layout;
    store_settings();
    refocus();
}

void App::refocus() {
    const auto& layout = settings_.layout;
    session_.focus_request = layout.shows(last_focused_) ? last_focused_ : layout.first();
}

std::optional<float> App::draw_divider(const char* id, Area area, bool vertical) {
    if (area.size.x < 1 || area.size.y < 1) {
        return std::nullopt;
    }
    ImGui::SetCursorScreenPos(area.position);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::SetNextItemAllowOverlap(); // Buttons lie on the toolbars.
    ImGui::InvisibleButton(id, area.size);
    ImGui::PopItemFlag();
    const auto& theme = session_.theme;
    const bool active = ImGui::IsItemActive();
    const bool bright = active || ImGui::IsItemHovered();
    auto& list = *ImGui::GetWindowDrawList();
    const ImVec2 end{area.position.x + area.size.x, area.position.y + area.size.y};
    list.AddRectFilled(area.position, end, bright ? theme.divider : theme.toolbar);
    const float dot = ImGui::GetFontSize() / 10;
    for (int i = -1; i <= 1; ++i) { // It can be held anywhere, but this shows it.
        const float along = static_cast<float>(i) * dot * 4;
        list.AddCircleFilled({area.position.x + area.size.x / 2 + (vertical ? 0 : along),
                              area.position.y + area.size.y / 2 + (vertical ? along : 0)},
                             dot, bright ? theme.text : theme.dim);
    }
    if (bright) {
        ImGui::SetMouseCursor(vertical ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
    }
    const auto mouse = ImGui::GetIO().MousePos;
    const float position = vertical ? mouse.x - area.position.x : mouse.y - area.position.y;
    if (ImGui::IsItemActivated()) {
        grab_ = position;
    }
    if (ImGui::IsItemDeactivated()) {
        if (settings_.layout.shows_all()) {
            settings_.full_layout = settings_.layout;
        }
        store_settings();
        refocus();
    }
    // A click without a movement changes nothing.
    if (!active || !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        return std::nullopt;
    }
    return (vertical ? mouse.x : mouse.y) - grab_;
}

void App::draw_panels() {
    auto& layout = settings_.layout;
    if (session_.focus_request != Panel::none && !layout.shows(session_.focus_request)) {
        layout.reveal(session_.focus_request, settings_.full_layout);
        store_settings();
    }
    session_.contents = {};
    places_ = {};
    const auto origin = ImGui::GetCursorScreenPos();
    const auto window = ImGui::GetContentRegionAvail();
    const float gap = std::ceil(ImGui::GetFontSize() / 3);
    const float bar = std::ceil(ImGui::GetFrameHeight() + gap);
    const float least = least_panel_height();
    const float width = std::max(window.x, 1.0F);
    float height = std::max(window.y - bar * 2, 1.0F);
    const std::array rows{layout.pattern, layout.middle(), layout.timeline};
    // The keyboard only gets what the panels don't need.
    const auto visible = std::ranges::count_if(rows, [](auto share) { return share > 0; });
    float keyboard = 0;
    if (settings_.keyboard) {
        keyboard = std::floor(std::min(KeyboardView::height(settings_.keyboard_size),
                                       height - least * static_cast<float>(visible)));
        keyboard = keyboard < ImGui::GetFontSize() * 2 ? 0 : keyboard;
    }
    height -= keyboard;
    const auto [pattern, middle, timeline] = distribute(rows, height, least);

    const float keyboard_top = origin.y + pattern;
    const float upper_bar = keyboard_top + keyboard;
    const float middle_top = upper_bar + bar;
    const float lower_bar = middle_top + middle;
    const auto panel = [&](Panel which, Area area, auto draw) {
        places_[static_cast<std::size_t>(which)] = area;
        if (area.size.x < 1 || area.size.y < 1) {
            return;
        }
        ImGui::SetCursorScreenPos(area.position);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, panel_padding());
        draw(area.size);
        ImGui::PopStyleVar();
    };
    panel(Panel::pattern, {origin, {width, pattern}},
          [&](ImVec2 size) { pattern_view_.draw(session_, size); });
    panel(Panel::keyboard, {{origin.x, keyboard_top}, {width, keyboard}}, [&](ImVec2 size) {
        if (const auto steps = keyboard_view_.draw(session_, size, settings_.keyboard_size);
            steps != 0) {
            resize_keyboard(steps);
        }
    });

    const bool with_menu = !has_header({width, pattern});
    places_[0] = {with_menu ? ImVec2(origin.x, upper_bar) : origin, {}};
    const float limit = pattern + middle;
    if (const auto wanted =
            draw_divider("upper toolbar", {{origin.x, upper_bar}, {width, bar}}, false)) {
        const auto top = snap_divider(*wanted - origin.y - keyboard, limit, least);
        layout.pattern = divider_share(top, limit, Arrangement::whole - layout.timeline);
    }
    draw_upper_toolbar({{origin.x + gap, upper_bar}, {width - gap * 2, bar}}, with_menu);

    if (middle > 0) {
        const float columns = std::max(width - gap, 1.0F);
        const float narrowest = ImGui::GetFontSize() * 8;
        const auto sizes = distribute({layout.controllers, Arrangement::whole - layout.controllers},
                                      columns, narrowest);
        const float left = sizes[0];
        panel(Panel::controllers, {{origin.x, middle_top}, {left, middle}},
              [&](ImVec2 size) { module_view_.draw(session_, platform_, size); });
        if (const auto wanted =
                draw_divider("columns", {{origin.x + left, middle_top}, {gap, middle}}, true)) {
            const auto position = snap_divider(*wanted - origin.x, columns, narrowest);
            layout.controllers = divider_share(position, columns, Arrangement::whole);
        }
        panel(Panel::modules, {{origin.x + left + gap, middle_top}, {columns - left, middle}},
              [&](ImVec2 size) { graph_view_.draw(session_, size); });
    }

    if (const auto wanted =
            draw_divider("lower toolbar", {{origin.x, lower_bar}, {width, bar}}, false)) {
        // From below, because the timeline is what changes.
        const float whole = middle + timeline;
        const auto below = snap_divider(middle_top + whole - *wanted, whole, least);
        layout.timeline = divider_share(below, whole, Arrangement::whole - layout.pattern);
    }
    draw_lower_toolbar({{origin.x + gap, lower_bar}, {width - gap * 2, bar}});
    panel(Panel::timeline, {{origin.x, lower_bar + bar}, {width, timeline}},
          [&](ImVec2 size) { timeline_view_.draw(session_, size); });

    if (session_.focused != Panel::none && !layout.shows(session_.focused)) {
        session_.focused = Panel::none; // Nobody drew it, so nobody noticed.
        if (session_.focus_request == Panel::none) {
            session_.focus_request = layout.first();
        }
    }
}

void App::draw_volume(float width) {
    auto volume = static_cast<int>(std::min(session_.project().global_volume, 1024U));
    ImGui::SetNextItemWidth(width);
    if (ImGui::SliderInt("##volume", &volume, 0, 256)) {
        session_.edit(
            "Change the volume",
            [&](core::Project& next) {
                next.global_volume = static_cast<std::uint32_t>(std::clamp(volume, 0, 1024));
            },
            "global-volume");
    }
    if (ImGui::IsItemDeactivated()) {
        session_.document().history().end_merge();
    }
    ImGui::SetItemTooltip("Volume of the song");
}

void App::draw_level(ImVec2 size) {
    const auto position = ImGui::GetCursorScreenPos();
    ImGui::Dummy(size);
    const auto& level = session_.level();
    ImGui::SetItemTooltip("Level of the output, from -60 dB to 0 dB. Red means that it clips.");
    auto& list = *ImGui::GetWindowDrawList();
    const float height = std::floor((size.y - 1) / 2);
    float y = position.y;
    for (const float value : {level.left, level.right}) {
        const float loudness = meter_length(value);
        list.AddRectFilled({position.x, y}, {position.x + size.x, y + height},
                           session_.theme.background);
        list.AddRectFilled({position.x, y}, {position.x + size.x * loudness, y + height},
                           value > 1 ? session_.theme.clipping : session_.theme.level);
        y += height + 1;
    }
}

std::string App::load_text() const {
    const auto& load = session_.load();
    auto use = std::format("{:.0f} %", static_cast<double>(load.average) * 100.0);
    return load.overruns > 0 ? std::format("{} dropouts   {}", load.overruns, use) : use;
}

Action App::toolbar_action(const ToolbarItem& item) const {
    // A click on a toolbar takes the focus from the panel that is meant.
    const bool timeline = last_focused_ == Panel::timeline;
    const bool modules = last_focused_ == Panel::modules;
    if (item.element == ToolbarElement::duplicate) {
        return timeline  ? Action::duplicate_pattern
               : modules ? Action::duplicate_module
                         : Action::duplicate_block;
    }
    if (item.element == ToolbarElement::chord) {
        return settings_.shortcuts.find(item.chord, timeline  ? Context::timeline
                                                    : modules ? Context::modules
                                                              : Context::everywhere);
    }
    return item.action;
}

void App::perform_from_toolbar(Action action) {
    session_.message.clear();
    if (info(action).context == Context::selection) {
        perform_selection(action, last_focused_);
    } else {
        perform(action);
    }
    if (session_.focus_request == Panel::none && session_.focused == Panel::none) {
        refocus();
    }
}

void App::draw_action_button(Action action, const std::string& label) {
    if (action == Action::count) { // A shortcut without a meaning here.
        ImGui::BeginDisabled();
        text_button("nothing", label, text_button_width(label));
        ImGui::EndDisabled();
        return;
    }
    const auto& history = session_.document().history();
    const auto* const name = action == Action::undo   ? history.undo_name()
                             : action == Action::redo ? history.redo_name()
                                                      : nullptr;
    // Before the action, which may change the name.
    const auto tip = std::format("{}{}{}  {}", info(action).label, name ? ": " : "",
                                 name ? *name : "", settings_.shortcuts.text(action));
    const bool nothing_left = name == nullptr && (action == Action::undo || action == Action::redo);
    const bool recording = action == Action::record && session_.recording();
    ImGui::BeginDisabled(nothing_left);
    ImGui::PushStyleColor(ImGuiCol_Text, recording ? session_.theme.clipping : session_.theme.text);
    const auto icon = icon_of(action);
    const bool pressed = icon && label.empty()
                             ? icon_button("action", *icon)
                             : text_button("action", label, text_button_width(label));
    ImGui::PopStyleColor();
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("%s", tip.c_str());
    if (pressed) {
        perform_from_toolbar(action);
    }
}

namespace {

/// The text on a button for an action, or nothing if it shows an icon.
std::string button_label(const ToolbarItem& item, Action action) {
    if (!item.label.empty()) {
        return item.label;
    }
    if (item.element == ToolbarElement::chord) {
        return chord_text(item.chord);
    }
    return icon_of(action) ? std::string() : std::string(info(action).label);
}

} // namespace

float App::toolbar_width(const ToolbarItem& item) const {
    const float unit = ImGui::GetFontSize();
    switch (item.element) {
    case ToolbarElement::action:
    case ToolbarElement::chord:
    case ToolbarElement::duplicate: {
        const auto label = button_label(item, toolbar_action(item));
        return label.empty() ? ImGui::GetFrameHeight() : text_button_width(label);
    }
    case ToolbarElement::volume:
        return unit * 9;
    case ToolbarElement::short_volume:
        return unit * 4;
    case ToolbarElement::level:
        return unit * 7;
    case ToolbarElement::tempo:
        return unit * 5;
    case ToolbarElement::tempo_and_ticks:
        return unit * 8;
    case ToolbarElement::clock:
        return ImGui::CalcTextSize("00:00").x;
    case ToolbarElement::state: // Room for growing numbers, so that nothing beside it moves.
        return ImGui::CalcTextSize("Recording line 00000   000 BPM").x;
    case ToolbarElement::load:
    case ToolbarElement::module_load:
        return std::max(text_button_width(load_text()), text_button_width("100 %"));
    }
    return 0;
}

void App::draw_toolbar_item(const ToolbarItem& item) {
    const float width = toolbar_width(item);
    const auto& project = session_.project();
    switch (item.element) {
    case ToolbarElement::action:
    case ToolbarElement::chord:
    case ToolbarElement::duplicate: {
        const auto action = toolbar_action(item);
        draw_action_button(action, button_label(item, action));
        break;
    }
    case ToolbarElement::volume:
    case ToolbarElement::short_volume:
        draw_volume(width);
        break;
    case ToolbarElement::level:
        draw_level({width, ImGui::GetFrameHeight()});
        break;
    case ToolbarElement::tempo:
    case ToolbarElement::tempo_and_ticks: {
        auto label = std::format("{} BPM", project.bpm);
        if (item.element == ToolbarElement::tempo_and_ticks) {
            label += std::format(" / {}", project.ticks_per_line);
        }
        if (ImGui::Button((label + "###tempo").c_str(), {width, 0})) {
            show_properties_ = true;
        }
        ImGui::SetItemTooltip("Tempo and ticks per line. Opens the properties of the song.");
        break;
    }
    case ToolbarElement::clock:
        ImGui::AlignTextToFramePadding();
        text(clock_text());
        break;
    case ToolbarElement::state: {
        const auto& status = session_.status();
        ImGui::AlignTextToFramePadding();
        text(std::format("{} line {}   {} BPM",
                         session_.recording() ? "Recording"
                         : status.playing     ? "Playing"
                                              : "Stopped",
                         status.line, status.bpm));
        break;
    }
    case ToolbarElement::load: {
        const auto use = load_text();
        const auto position = ImGui::GetCursorScreenPos();
        ImGui::Dummy({width, ImGui::GetFrameHeight()});
        ImGui::SetItemTooltip("Processor use of the sound\n%s", session_.sound_status().c_str());
        draw_text(*ImGui::GetWindowDrawList(),
                  {position.x + width - ImGui::CalcTextSize(use.c_str()).x,
                   position.y + ImGui::GetStyle().FramePadding.y},
                  session_.theme.text, use, width);
        break;
    }
    case ToolbarElement::module_load:
        if (text_button("load", load_text(), width)) {
            ImGui::OpenPopup("module load");
        }
        ImGui::SetItemTooltip("Processor use of the sound. Click for that of the modules.\n%s",
                              session_.sound_status().c_str());
        draw_module_load();
        break;
    }
}

void App::draw_module_load() {
    if (!ImGui::BeginPopup("module load")) {
        return;
    }
    const auto& loads = session_.load().modules;
    const auto load_of = [&](std::size_t slot) { return slot < loads.size() ? loads[slot] : 0.0F; };
    const auto& project = session_.project();
    std::vector<std::size_t> slots;
    for (std::size_t i = 0; i < project.modules.size(); ++i) {
        if (project.has_module(static_cast<std::int64_t>(i))) {
            slots.push_back(i);
        }
    }
    std::ranges::stable_sort(slots, std::greater{}, load_of);
    std::optional<std::size_t> chosen;
    const float width = ImGui::GetFontSize() * 18;
    ImGui::BeginChild("modules",
                      {width, ImGui::GetTextLineHeightWithSpacing() *
                                  static_cast<float>(std::min<std::size_t>(slots.size() + 1, 16))},
                      ImGuiChildFlags_NavFlattened);
    for (const auto slot : slots) {
        ImGui::PushID(static_cast<int>(slot));
        if (ImGui::Selectable("##module", slot == session_.module)) {
            chosen = slot;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine(0, 0);
        text(std::format("{:4.1f} %   {:02X} {}", static_cast<double>(load_of(slot)) * 100.0, slot,
                         project.modules[slot]->name));
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::EndPopup();
    if (chosen) {
        session_.select_module(*chosen);
        session_.focus_request = Panel::modules;
    }
}

Area App::draw_toolbar(ToolbarPlace place, Area area, float reserved) {
    const auto& items = toolbars_.at(static_cast<std::size_t>(place)).items;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float top = area.position.y + std::floor((area.size.y - ImGui::GetFrameHeight()) / 2);
    float left = area.position.x;
    float right = area.position.x + area.size.x;
    ImGui::PushID(static_cast<int>(place));
    // Those at the right come first, such as the play buttons. What doesn't fit is in the menus.
    for (const bool from_right : {true, false}) {
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto& item = items[i];
            if (item.from_right != from_right) {
                continue;
            }
            const float width = toolbar_width(item);
            if (left + width + reserved > right) {
                continue;
            }
            ImGui::SetCursorScreenPos({from_right ? right - width : left, top});
            ImGui::PushID(static_cast<int>(i));
            draw_toolbar_item(item);
            ImGui::PopID();
            (from_right ? right : left) += from_right ? -(width + spacing) : width + spacing;
        }
    }
    ImGui::PopID();
    return {{left, area.position.y}, {std::max(right - left, 0.0F), area.size.y}};
}

void App::draw_upper_toolbar(Area area, bool with_menu) {
    const float square = ImGui::GetFrameHeight();
    if (with_menu && area.size.x >= square) { // Whatever the user has there, the menu is needed.
        ImGui::SetCursorScreenPos(
            {area.position.x, area.position.y + std::floor((area.size.y - square) / 2)});
        if (icon_button("main menu", Icon::main_menu)) {
            perform(Action::open_menu);
        }
        ImGui::SetItemTooltip("Main menu  %s", settings_.shortcuts.text(Action::open_menu).c_str());
        const float used = square + ImGui::GetStyle().ItemSpacing.x;
        area.position.x += used;
        area.size.x -= used;
    }
    draw_toolbar(ToolbarPlace::upper, area);
}

void App::draw_lower_toolbar(Area area) {
    // Messages are seen in any case. While there is one, less of the rest may fit.
    const auto space =
        draw_toolbar(ToolbarPlace::lower, area, std::min(messages_width(), area.size.x));
    if (space.size.x < 1) {
        return;
    }
    ImGui::SetCursorScreenPos(
        {space.position.x,
         area.position.y + std::floor((area.size.y - ImGui::GetFrameHeight()) / 2)});
    // Not a child, or a click would take the focus from the panels.
    ImGui::PushClipRect(space.position,
                        {space.position.x + space.size.x, area.position.y + area.size.y}, true);
    draw_messages();
    ImGui::PopClipRect();
}

float App::messages_width() const {
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    float width = 0;
    if (!session_.message.empty()) {
        width += ImGui::CalcTextSize(session_.message.c_str()).x + spacing;
    }
    if (export_) {
        width += text_button_width("Cancel") + spacing + ImGui::GetFontSize() * 10;
    }
    return std::ceil(width);
}

void App::draw_messages() {
    ImGui::AlignTextToFramePadding();
    if (!session_.message.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, session_.theme.cursor);
        text(session_.message);
        ImGui::PopStyleColor();
        ImGui::SameLine();
    }
    if (export_) {
        if (ImGui::Button("Cancel")) {
            export_->cancel();
        }
        ImGui::SameLine();
        ImGui::ProgressBar(export_->progress(), {ImGui::GetFontSize() * 10, 0});
    }
}

void App::draw_floating_toolbar() {
    if (!settings_.toolbars.floating) {
        return;
    }
    const float unit = ImGui::GetFontSize();
    const auto screen = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({screen.x - unit * 2, screen.y - unit * 2}, ImGuiCond_FirstUseEver,
                            {1, 1});
    bool open = true;
    if (ImGui::Begin("Toolbar", &open,
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse |
                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                         ImGuiWindowFlags_NoSavedSettings)) {
        const auto& items = toolbars_.at(static_cast<std::size_t>(ToolbarPlace::floating)).items;
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        float used = 0;
        for (std::size_t i = 0; i < items.size(); ++i) {
            const float width = toolbar_width(items[i]);
            if (i > 0 && used + width < screen.x * 0.8F) {
                ImGui::SameLine();
            } else {
                used = 0;
            }
            used += width + spacing;
            ImGui::PushID(static_cast<int>(i));
            draw_toolbar_item(items[i]);
            ImGui::PopID();
        }
        if (items.empty()) {
            ImGui::TextUnformatted("The settings say what is here.");
        }
        // The keyboard stays with the panels.
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::IsAnyMouseDown() &&
            !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup) &&
            session_.focus_request == Panel::none) {
            refocus();
        }
    }
    ImGui::End();
    if (!open) {
        settings_.toolbars.floating = false;
        store_settings();
        refocus();
    }
}

bool App::run_shortcut(std::initializer_list<Context> contexts) {
    const bool typing = ImGui::GetIO().WantTextInput;
    const bool on_canvas = session_.focused == Panel::pattern ||
                           session_.focused == Panel::timeline ||
                           session_.focused == Panel::modules;
    for (std::size_t i = 0; i < action_count; ++i) {
        const auto& action = info(static_cast<Action>(i));
        if (std::ranges::find(contexts, action.context) == contexts.end()) {
            continue;
        }
        for (const auto chord : settings_.shortcuts[action.action]) {
            const auto key = static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_);
            if (!chord_pressed(chord) || key == session_.used_key ||
                (typing && (action.context != Context::everywhere || is_for_text(chord))) ||
                (!on_canvas && is_for_widgets(chord))) {
                continue;
            }
            session_.message.clear();
            if (action.action == Action::quit && key == ImGuiKey_Escape &&
                !session_.document().modified()) {
                ask_quit_ = true; // Too easy to press by mistake.
            } else {
                perform(action.action);
            }
            return true; // The action may have changed the focus.
        }
    }
    return false;
}

void App::handle_shortcuts() {
    if (!has_keys(session_)) {
        return;
    }
    const auto own = session_.focused == Panel::timeline  ? Context::timeline
                     : session_.focused == Panel::modules ? Context::modules
                                                          : Context::everywhere;
    if (run_shortcut({Context::everywhere, Context::selection, own})) {
        return;
    }
    // What the panel doesn't use is for the pattern.
    if (session_.focused != Panel::pattern && session_.used_key == ImGuiKey_None &&
        !ImGui::GetIO().WantTextInput &&
        !(own == Context::everywhere && ImGui::IsKeyPressed(ImGuiKey_Enter))) {
        pattern_view_.type(session_);
    }
    run_shortcut({Context::pattern});
}

void App::set_shortcuts(KeyPreset preset) {
    settings_.shortcuts.reset(preset);
    store_settings();
}

void App::perform(Action action) {
    if (action == Action::load_module) {
        choose_file(FileKind::open_module, {},
                    [this](const std::filesystem::path& path) { add_module_file(path); });
        return;
    }
    if (action == Action::save_module) {
        save_module();
        return;
    }
    switch (info(action).context) {
    case Context::selection:
        perform_selection(action, session_.focused);
        return;
    case Context::pattern:
        pattern_view_.perform(session_, action);
        return;
    case Context::timeline:
        timeline_view_.perform(session_, action);
        return;
    case Context::modules:
        graph_view_.perform(session_, action);
        return;
    default:
        break;
    }
    switch (action) {
    case Action::new_song:
        unless_unsaved([this] {
            if (has_template()) {
                ask_new_ = true;
            } else {
                new_song(false);
            }
        });
        break;
    case Action::open_song:
        unless_unsaved([this] {
            choose_file(FileKind::open_song, session_.document().path(),
                        [this](const std::filesystem::path& path) { open(path); });
        });
        break;
    case Action::save_song:
        save({});
        break;
    case Action::save_song_as:
        save_as({});
        break;
    case Action::save_backup:
        save_backup();
        break;
    case Action::merge_song:
        choose_file(FileKind::open_song, session_.document().path(),
                    [this](const std::filesystem::path& path) { merge(path); });
        break;
    case Action::export_song:
        session_.settle();
        ask_export_ = true;
        break;
    case Action::export_midi:
        export_midi();
        break;
    case Action::quit:
        request_quit();
        break;
    case Action::close_song_inside:
        session_.close_inside();
        break;
    case Action::undo:
        session_.undo();
        break;
    case Action::redo:
        session_.redo();
        break;
    case Action::play_song:
        session_.play(0);
        break;
    case Action::play_from_cursor:
        session_.play(session_.cursor_song_line());
        break;
    case Action::play_pattern:
        session_.play_pattern();
        break;
    case Action::stop:
        session_.stop();
        break;
    case Action::go_to_start:
        session_.seek(0);
        break;
    case Action::toggle_repeat:
        session_.timeline_look.repeat = !session_.timeline_look.repeat;
        break;
    case Action::record:
        session_.toggle_recording();
        break;
    case Action::pattern_to_timeline:
        session_.timeline_cursor = static_cast<std::int32_t>(
            std::min<std::int64_t>(session_.cursor_song_line(), core::EditLimits::position));
        session_.focus_request = Panel::timeline;
        break;
    case Action::timeline_to_pattern:
        if (const auto slot = core::pattern_at(session_.project(), session_.timeline_cursor,
                                               session_.pattern_slot)) {
            session_.select_pattern(*slot);
            session_.cursor.line = static_cast<std::uint32_t>(
                std::int64_t{session_.timeline_cursor} - session_.project().patterns[*slot].x);
            session_.focus_request = Panel::pattern;
        } else {
            session_.message = "No pattern is at the cursor of the timeline";
        }
        break;
    case Action::toggle_play:
        if (session_.status().playing) {
            session_.stop();
        } else {
            session_.play(session_.cursor_song_line());
        }
        break;
    case Action::focus_pattern:
        session_.focus_request = Panel::pattern;
        break;
    case Action::focus_timeline:
        session_.focus_request = Panel::timeline;
        break;
    case Action::focus_modules:
        session_.focus_request = Panel::modules;
        break;
    case Action::focus_controllers:
        session_.focus_request = Panel::controllers;
        break;
    case Action::octave_up:
        session_.octave = std::min(session_.octave + 1, 9);
        break;
    case Action::octave_down:
        session_.octave = std::max(session_.octave - 1, 0);
        break;
    case Action::octave_0:
    case Action::octave_1:
    case Action::octave_2:
    case Action::octave_3:
    case Action::octave_4:
    case Action::octave_5:
    case Action::octave_6:
    case Action::octave_7:
    case Action::octave_8:
        session_.octave = static_cast<int>(action) - static_cast<int>(Action::octave_0);
        break;
    case Action::toggle_navigation:
        session_.navigating = !session_.navigating;
        break;
    case Action::module_left:
    case Action::module_right:
    case Action::module_up:
    case Action::module_down:
    case Action::next_module:
    case Action::previous_module:
    case Action::next_synth:
    case Action::previous_synth:
        graph_view_.perform(session_, action);
        break;
    case Action::larger:
        settings_.set_scale(settings_.scale + 0.1F);
        store_settings();
        break;
    case Action::smaller:
        settings_.set_scale(settings_.scale - 0.1F);
        store_settings();
        break;
    case Action::show_keyboard:
        settings_.keyboard = !settings_.keyboard;
        store_settings();
        break;
    case Action::larger_keyboard:
        resize_keyboard(1);
        break;
    case Action::smaller_keyboard:
        resize_keyboard(-1);
        break;
    case Action::floating_toolbar:
        settings_.toolbars.floating = !settings_.toolbars.floating;
        store_settings();
        break;
    case Action::theremin:
        session_.show_theremin = true;
        break;
    case Action::help:
        show_help_ = true;
        break;
    case Action::song_properties:
        show_properties_ = true;
        break;
    case Action::open_menu:
        session_.menu_request = Panel::none;
        break;
    case Action::open_panel_menu:
        session_.menu_request = last_focused_;
        break;
    case Action::layout_all:
    case Action::layout_timeline:
    case Action::layout_pattern:
    case Action::layout_modules_and_controllers:
    case Action::layout_controllers:
    case Action::layout_modules:
        set_layout(arrange(preset_for(action), settings_.full_layout));
        break;
    case Action::next_layout:
        set_layout(arrange(neighbour(preset_of(settings_.layout), 1), settings_.full_layout));
        break;
    case Action::previous_layout:
        set_layout(arrange(neighbour(preset_of(settings_.layout), -1), settings_.full_layout));
        break;
    case Action::toggle_edit:
        session_.writing = !session_.writing;
        break;
    case Action::toggle_follow:
        session_.follow = !session_.follow;
        break;
    default:
        break;
    }
}

void App::unless_unsaved(std::function<void()> next) {
    session_.settle();
    if (!session_.document().modified()) {
        next();
        return;
    }
    after_unsaved_ = std::move(next);
    ask_unsaved_ = true;
}

void App::request_quit() {
    unless_unsaved([this] {
        autosave_.discard();
        finished_ = true;
    });
}

void App::request_open(const std::filesystem::path& path) {
    unless_unsaved([this, path] { open(path); });
}

void App::open(const std::filesystem::path& path) {
    const auto result = session_.document().open(path);
    if (result.error.empty()) {
        autosave_.discard();
        settings_.add_recent(path);
        store_settings();
    }
    opened(editor::to_utf8(path.filename()), result);
}

void App::opened(const std::string& name, const editor::Document::OpenResult& result) {
    if (!result.error.empty()) {
        show_report("Can't open " + name, {result.error});
        return;
    }
    session_.song_replaced();
    last_focused_ = Panel::pattern;
    refocus();
    auto lines = lines_of(result.issues);
    for (const auto& issue : session_.player().issues()) {
        lines.push_back(formats::printable(issue));
    }
    if (!lines.empty()) {
        show_report("Not everything in " + name + " is supported", std::move(lines));
    }
}

std::vector<std::string> App::lines_of(const std::vector<formats::ImportIssue>& issues) {
    std::vector<std::string> lines;
    for (const auto& issue : issues) {
        lines.push_back(issue.count > 1 ? std::format("{} ({} times)", issue.message, issue.count)
                                        : issue.message);
    }
    return lines;
}

std::filesystem::path App::template_file() const {
    return folder_ / (std::string("template") + song_extension);
}

bool App::has_template() const {
    std::error_code ignored;
    return std::filesystem::exists(template_file(), ignored);
}

void App::start() {
    if (settings_.files.reopen && !settings_.recent.empty()) {
        open(std::filesystem::path(settings_.recent.front())); // open() changes the list.
    } else if (has_template()) {
        new_song(true);
    }
}

void App::new_song(bool from_template) {
    autosave_.discard();
    if (from_template) {
        opened("the template", session_.document().start_from(template_file()));
    } else {
        session_.document().reset();
        session_.song_replaced();
    }
}

void App::set_template() {
    session_.settle();
    std::error_code ignored; // Writing reports the problem.
    std::filesystem::create_directories(folder_, ignored);
    if (auto error = session_.document().save_copy(template_file()); !error.empty()) {
        show_report("Can't save the template", {error});
    } else {
        session_.message = "New songs can begin like this one now";
    }
}

void App::remove_template() {
    std::error_code error;
    std::filesystem::remove(template_file(), error);
    session_.message =
        error ? "Can't delete the template: " + error.message() : "The template is deleted";
}

void App::draw_template_items() {
    if (ImGui::MenuItem("Use this song as the template")) {
        set_template();
    }
    if (ImGui::MenuItem("Delete the template", nullptr, false, has_template())) {
        remove_template();
    }
}

void App::save_backup() {
    session_.settle();
    const auto& document = session_.document();
    const auto path = document.path().empty() ? folder_ / (std::string("backup") + song_extension)
                                              : editor::beside(document.path(), "backup");
    std::error_code ignored;
    std::filesystem::create_directories(path.parent_path(), ignored);
    if (auto error = document.save_copy(path); !error.empty()) {
        show_report("Can't save the backup copy", {error});
    } else {
        session_.message = "Saved a copy as " + editor::to_utf8(path);
    }
}

void App::merge(const std::filesystem::path& path) {
    const auto name = editor::to_utf8(path.filename());
    const auto file = formats::read_file(path);
    if (!file.error.empty()) {
        show_report("Can't open " + name, {file.error});
        return;
    }
    const auto song = editor::read_any_song(file.bytes);
    if (!song.value) {
        show_report("Can't open " + name, {song.error});
        return;
    }
    session_.settle();
    editor::Merged merged;
    session_.edit("Merge a song", [&](core::Project& next) {
        merged = editor::merge_project(next, *song.value, session_.timeline_cursor);
        return merged.done;
    });
    if (!merged.done) {
        show_report("Can't merge " + name, {"The two songs have too many patterns or modules"});
        return;
    }
    if (!merged.patterns.empty()) {
        session_.select_patterns(merged.patterns, merged.patterns.front());
    }
    if (!merged.modules.empty()) {
        session_.select_modules(merged.modules, merged.modules.front());
    }
    session_.message = "Merged " + name;
    auto lines = lines_of(song.issues);
    lines.insert(lines.end(), merged.notes.begin(), merged.notes.end());
    if (!lines.empty()) {
        show_report(name + " may sound different now", std::move(lines));
    }
}

void App::export_midi() {
    session_.settle();
    auto result = editor::midi_from_song(session_.document().history().project());
    if (!result.error.empty()) {
        show_report("Can't export as MIDI", {result.error});
        return;
    }
    auto suggestion = session_.document().path().empty()
                          ? editor::from_utf8(session_.document().title())
                          : session_.document().path();
    suggestion.replace_extension(".mid");
    choose_file(FileKind::export_midi, suggestion,
                [this, result = std::move(result)](const std::filesystem::path& chosen) {
                    const auto path = with_extension(chosen, ".mid");
                    const auto bytes = formats::write_midi(result.file);
                    if (auto error = formats::replace_file(path, bytes); !error.empty()) {
                        show_report("Can't export as MIDI", {error});
                        return;
                    }
                    const auto name = editor::to_utf8(path.filename());
                    session_.message = "Exported " + name;
                    if (!result.notes.empty()) {
                        show_report("Not everything fits into " + name, result.notes);
                    }
                });
}

bool App::save_to(const std::filesystem::path& path) {
    session_.settle();
    if (settings_.files.keep_previous) {
        if (auto error = editor::keep_previous(path); !error.empty()) {
            show_report("The song isn't saved, because the old file can't be kept", {error});
            return false;
        }
    }
    if (auto error = session_.document().save(path); !error.empty()) {
        show_report("Can't save the song", {error});
        return false;
    }
    autosave_.discard();
    settings_.add_recent(path);
    store_settings();
    session_.message = "Saved " + session_.document().title();
    return true;
}

void App::save(std::function<void()> next) {
    if (session_.document().path().empty()) {
        save_as(std::move(next));
    } else if (save_to(session_.document().path()) && next) {
        next();
    }
}

void App::save_as(std::function<void()> next) {
    const auto& document = session_.document();
    auto suggestion = document.path();
    if (suggestion.empty()) {
        suggestion = editor::from_utf8(document.title());
        suggestion += song_extension;
    }
    choose_file(FileKind::save_song, suggestion,
                [this, next = std::move(next)](const std::filesystem::path& path) {
                    if (save_to(with_extension(path, song_extension)) && next) {
                        next();
                    }
                });
}

void App::choose_file(FileKind kind, const std::filesystem::path& suggestion,
                      std::function<void(const std::filesystem::path&)> done) {
    platform_.choose_file(kind, suggestion,
                          [this, suggestion, done = std::move(done)](const ChosenFile& file) {
                              if (!file.error.empty()) {
                                  typed_path_ = editor::to_utf8(suggestion);
                                  after_path_ = done;
                                  ask_path_ = true;
                              } else if (!file.path.empty()) {
                                  done(file.path);
                              }
                          });
}

void App::show_report(std::string title, std::vector<std::string> lines) {
    add_to_log(title);
    for (const auto& line : lines) {
        add_to_log("  " + line);
    }
    report_title_ = std::move(title);
    report_ = std::move(lines);
    show_report_ = true;
}

void App::add_module_file(const std::filesystem::path& path) {
    const auto file = formats::read_file(path);
    if (!file.error.empty()) {
        show_report("Can't open the module", {file.error});
        return;
    }
    auto result = formats::read_module(file.bytes);
    if (!result.value) {
        show_report("Can't open the module", {result.error});
        return;
    }
    std::optional<std::size_t> added;
    session_.edit("Add a module from a file", [&](core::Project& next) {
        added = core::add_module(next, std::move(*result.value));
        return added && (core::connect(next, *added, 0) || true);
    });
    if (added) {
        session_.select_module(*added);
    }
    if (!result.issues.empty()) {
        show_report("Not everything in the module is supported", lines_of(result.issues));
    }
}

void App::save_module() {
    session_.store_midi();
    const auto* const module = session_.selected_module();
    if (module == nullptr || session_.module == 0) {
        session_.message = "Select a module other than the output";
        return;
    }
    auto suggestion = editor::file_name(module->name, "module");
    suggestion += module_extension;
    choose_file(FileKind::save_module, suggestion,
                [this, copy = *module](const std::filesystem::path& chosen) {
                    const auto path = with_extension(chosen, module_extension);
                    const auto written = formats::write_module(copy);
                    const auto error = written.error.empty()
                                           ? formats::replace_file(path, written.bytes)
                                           : written.error;
                    if (error.empty()) {
                        session_.message = "Saved " + editor::to_utf8(path.filename());
                    } else {
                        show_report("Can't save the module", {error});
                    }
                });
}

void App::open_brush() {
    choose_file(FileKind::open_brush, {}, [this](const std::filesystem::path& path) {
        const auto file = formats::read_file(path);
        auto read = file.error.empty() ? editor::read_brush(file.bytes)
                                       : editor::ReadBrush{std::nullopt, file.error};
        if (!read.clip) {
            show_report("Can't open the brush", {read.error});
            return;
        }
        session_.brush.set(std::move(*read.clip));
        session_.message = "Opened " + editor::to_utf8(path.filename());
    });
}

void App::save_brush() {
    auto suggestion = std::filesystem::path("brush");
    suggestion += brush_extension;
    choose_file(FileKind::save_brush, suggestion,
                [this, clip = session_.brush.clip()](const std::filesystem::path& chosen) {
                    const auto path = with_extension(chosen, brush_extension);
                    const auto written = editor::write_brush(clip);
                    const auto error = written.error.empty()
                                           ? formats::replace_file(path, written.bytes)
                                           : written.error;
                    if (error.empty()) {
                        session_.message = "Saved " + editor::to_utf8(path.filename());
                    } else {
                        show_report("Can't save the brush", {error});
                    }
                });
}

void App::draw_dialogs() {
    // Only one at a time: a second one waits until the first is closed.
    const auto open = [](bool& wanted, const char* name) {
        if (wanted && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) {
            wanted = false;
            ImGui::OpenPopup(name);
        }
    };
    open(ask_recovery_, recovery_dialog);
    open(show_report_, report_dialog);
    open(ask_new_, new_dialog);
    open(ask_unsaved_, unsaved_dialog);
    open(ask_path_, path_dialog);
    open(ask_export_, export_dialog);
    open(show_properties_, properties_dialog);
    open(session_.show_pattern_properties, pattern_dialog);
    if (session_.show_module_properties) {
        session_.find_midi_outputs();
    }
    open(session_.show_module_properties, module_dialog);
    open(session_.show_midi, midi_dialog);
    open(ask_quit_, quit_dialog);
    open(show_help_, help_dialog);
    open(show_about_, about_dialog);
    open(ask_reset_, reset_dialog);
    if (show_settings_ && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) {
        drivers_ = platform_.drivers();
        outputs_ = platform_.outputs(settings_.sound.driver);
        inputs_ = platform_.inputs(settings_.sound.driver);
        midi_inputs_.clear();
        for (auto& port : platform_.midi_inputs()) { // Devices with the same name are used alike.
            if (std::ranges::find(midi_inputs_, port) == midi_inputs_.end()) {
                midi_inputs_.push_back(std::move(port));
            }
        }
    }
    open(show_settings_, settings_dialog);
    draw_recovery_dialog();
    draw_report_dialog();
    draw_new_dialog();
    draw_unsaved_dialog();
    draw_path_dialog();
    draw_export_dialog();
    draw_properties_dialog();
    draw_pattern_dialog();
    draw_module_dialog();
    draw_midi_dialog();
    pattern_tools_.draw(session_);
    theremin_view_.draw(session_);
    draw_quit_dialog();
    draw_help_dialog();
    draw_about_dialog();
    draw_reset_dialog();
    draw_settings_dialog();
}

void App::draw_quit_dialog() {
    if (!begin_dialog(quit_dialog)) {
        return;
    }
    ImGui::TextUnformatted("Quit the program?");
    if (dialog_button("Quit", 1, false)) {
        ImGui::CloseCurrentPopup();
        request_quit();
    }
    ImGui::SetItemDefaultFocus();
    ImGui::SameLine();
    if (dialog_button("Cancel", 2, true) || cancelled()) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void App::draw_module_dialog() {
    if (!begin_dialog(module_dialog)) {
        return;
    }
    GraphView::draw_properties(session_);
    if (dialog_button("Close", 1, true) || (cancelled() && !ImGui::IsAnyItemActive())) {
        session_.document().history().end_merge();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void App::draw_midi_dialog() {
    if (!begin_dialog(midi_dialog)) {
        return;
    }
    module_view_.draw_midi(session_);
    if (dialog_button("Close", 1, true) || (cancelled() && !ImGui::IsAnyItemActive())) {
        session_.document().history().end_merge();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void App::draw_pattern_dialog() {
    if (!begin_dialog(pattern_dialog)) {
        return;
    }
    PatternView::draw_properties(session_);
    if (dialog_button("Close", 1, true) || (cancelled() && !ImGui::IsAnyItemActive())) {
        session_.document().history().end_merge();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void App::draw_new_dialog() {
    if (!begin_dialog(new_dialog)) {
        return;
    }
    ImGui::TextUnformatted("Begin with the template, or with an empty song?");
    std::optional<bool> from_template;
    if (dialog_button("Template", 1, false)) {
        from_template = true;
    }
    ImGui::SetItemDefaultFocus();
    ImGui::SameLine();
    if (dialog_button("Empty", 2, false)) {
        from_template = false;
    }
    ImGui::SameLine();
    if (dialog_button("Cancel", 3, true) || cancelled() || from_template) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    if (from_template) {
        new_song(*from_template);
    }
}

void App::draw_unsaved_dialog() {
    if (!begin_dialog(unsaved_dialog)) {
        return;
    }
    text("Save the changes to " + session_.document().title() + "?");
    std::function<void()> next;
    bool save_first = false;
    if (dialog_button("Save", 1, false)) {
        next = std::move(after_unsaved_);
        save_first = true;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SetItemDefaultFocus();
    ImGui::SameLine();
    if (dialog_button("Don't save", 2, false)) {
        next = std::move(after_unsaved_);
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (dialog_button("Cancel", 3, true) || cancelled()) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    if (save_first) {
        save(std::move(next));
    } else if (next) {
        next();
    }
}

void App::draw_report_dialog() {
    if (!begin_dialog(report_dialog)) {
        return;
    }
    text(report_title_);
    ImGui::BeginChild("lines",
                      {ImGui::GetFontSize() * 40,
                       ImGui::GetTextLineHeightWithSpacing() *
                           static_cast<float>(std::clamp<std::size_t>(report_.size() + 1, 2, 20))},
                      ImGuiChildFlags_Borders);
    for (const auto& line : report_) {
        ImGui::PushTextWrapPos(0.0F);
        text(line);
        ImGui::PopTextWrapPos();
    }
    ImGui::EndChild();
    if (dialog_button("Close", 1, true) || cancelled()) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::SetItemDefaultFocus();
    ImGui::EndPopup();
}

void App::draw_path_dialog() {
    if (!begin_dialog(path_dialog)) {
        return;
    }
    ImGui::TextUnformatted("The system can't show a file dialog. Type the path of the file:");
    if (ImGui::IsWindowAppearing()) {
        ImGui::SetKeyboardFocusHere();
    }
    edit_text("##path", typed_path_, ImGui::GetFontSize() * 40);
    const bool entered = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Enter, false);
    std::function<void(const std::filesystem::path&)> next;
    if ((ImGui::Button("OK") || entered) && !typed_path_.empty()) {
        next = std::move(after_path_);
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    if (next) {
        next(editor::from_utf8(typed_path_));
    }
}

void App::draw_export_dialog() {
    if (!begin_dialog(export_dialog)) {
        return;
    }
    const float width = ImGui::GetFontSize() * 10;
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo("Sample rate",
                          std::format("{} Hz", export_settings_.sample_rate).c_str())) {
        for (const auto rate : SoundSettings::rates) {
            if (ImGui::Selectable(std::format("{} Hz", rate).c_str(),
                                  rate == export_settings_.sample_rate)) {
                export_settings_.sample_rate = rate;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SetNextItemWidth(width);
    ImGui::InputDouble("Seconds after the last line", &export_settings_.tail_seconds, 1.0, 5.0,
                       "%.1f");
    export_settings_.tail_seconds = std::clamp(export_settings_.tail_seconds, 0.0, 60.0);
    ImGui::Checkbox("One file for each module", &export_settings_.split);
    ImGui::SetItemTooltip("Of those that are linked to the output. Together they sound like the "
                          "song.\nTheir names begin with the one that you choose.");
    bool chosen = false;
    if (dialog_button("Choose a file...", 1, false)) {
        chosen = true;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SetItemDefaultFocus();
    ImGui::SameLine();
    if (dialog_button("Cancel", 2, true) || cancelled()) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    if (!chosen) {
        return;
    }
    auto suggestion = session_.document().path().empty()
                          ? editor::from_utf8(session_.document().title())
                          : session_.document().path();
    suggestion.replace_extension(".wav");
    choose_file(FileKind::export_wav, suggestion, [this](const std::filesystem::path& path) {
        export_ = std::make_unique<editor::Export>(session_.document().history().project(),
                                                   with_extension(path, ".wav"), export_settings_);
    });
}

void App::draw_properties_dialog() {
    if (!begin_dialog(properties_dialog)) {
        return;
    }
    const float width = ImGui::GetFontSize() * 12;
    std::string name = session_.project().name;
    if (edit_text("Title", name, width)) {
        session_.edit(
            "Rename the song", [&](core::Project& next) { next.name = name; }, "song-name");
    }
    auto bpm = session_.project().bpm;
    if (edit_number("BPM", bpm, 1, 800, width)) {
        session_.edit("Change the tempo", [&](core::Project& next) { next.bpm = bpm; });
    }
    auto ticks = session_.project().ticks_per_line;
    if (edit_number("Ticks per line", ticks, 1, 31, width)) {
        session_.edit("Change the speed",
                      [&](core::Project& next) { next.ticks_per_line = ticks; });
    }
    draw_volume(width);
    ImGui::SameLine();
    ImGui::TextUnformatted("Volume");
    bool whole_ticks = session_.project().whole_tick_delays;
    if (ImGui::Checkbox("Delays in whole ticks", &whole_ticks)) {
        session_.edit("Change the delays",
                      [&](core::Project& next) { next.whole_tick_delays = whole_ticks; });
    }
    ImGui::SetItemTooltip("Effects 40 to 5F round down to a tick, as in SunVox.\n"
                          "Otherwise they are exact.");

    ImGui::SeparatorText("Time grid");
    const auto grid = editor::grid_of(session_.project());
    constexpr auto longest = static_cast<std::int32_t>(core::Project::max_grid);
    auto beat = static_cast<std::int32_t>(grid.beat);
    if (edit_number("Lines per beat", beat, 1, longest, width)) {
        session_.edit("Change the time grid", [&](core::Project& next) {
            next.grid_beat = static_cast<std::uint32_t>(beat);
        });
    }
    auto bar = static_cast<std::int32_t>(grid.bar);
    if (edit_number("Beats per bar", bar, 0, longest, width)) {
        session_.edit("Change the time grid", [&](core::Project& next) {
            next.grid_bar = static_cast<std::uint32_t>(bar);
        });
    }
    ImGui::SetItemTooltip("0 for no bars");
    ImGui::SeparatorText("Another MIDI device can");
    const auto edit_sync = [&](const char* label, std::uint32_t flag, const char* tooltip) {
        bool on = (session_.project().sync & flag) != 0;
        if (ImGui::Checkbox(label, &on)) {
            session_.edit("Change the sync", [&](core::Project& next) { next.sync ^= flag; });
        }
        ImGui::SetItemTooltip("%s", tooltip);
    };
    edit_sync("Start and stop the song", core::Project::sync_transport,
              "Choose the device in the settings, on the MIDI page");
    ImGui::SameLine();
    edit_sync("Set the tempo", core::Project::sync_tempo,
              "The song follows its clock instead of the tempo above and tempo effects");
    ImGui::SameLine();
    edit_sync("Move it", core::Project::sync_position,
              "To the song position that the device sends");
    if (const auto version = session_.project().version; version != 0) {
        const auto number = [](std::uint32_t value) {
            return std::format("{}.{}.{}.{}", value >> 24U, (value >> 16U) & 0xFFU,
                               (value >> 8U) & 0xFFU, value & 0xFFU);
        };
        const auto base = session_.project().base_version;
        ImGui::Separator();
        text(std::format("Imported from SunVox {}{}", number(version),
                         base != 0 ? ", begun in " + number(base) : ""));
    }
    if (ImGui::Button("Close") ||
        (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsAnyItemActive())) {
        session_.document().history().end_merge();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void App::draw_recovery_dialog() {
    if (!begin_dialog(recovery_dialog)) {
        return;
    }
    ImGui::TextUnformatted("A session ended without saving its song, or is still running.");
    text(std::format("There {} of unsaved work.",
                     leftovers_.size() == 1 ? "is 1 copy"
                                            : std::format("are {} copies", leftovers_.size())));
    const auto file = leftovers_.empty() ? std::filesystem::path() : leftovers_.front();
    bool recover = false;
    if (dialog_button("Open the latest", 1, false)) {
        recover = true;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SetItemDefaultFocus();
    ImGui::SameLine();
    if (dialog_button("Keep for later", 2, false) || cancelled()) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete all copies")) {
        for (const auto& leftover : leftovers_) {
            std::error_code ignored;
            std::filesystem::remove(leftover, ignored);
        }
        leftovers_.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    if (recover && !file.empty()) {
        // The copy stays until this session has written one of its own, and is offered again.
        opened("the copy", session_.document().recover(file));
    }
}

void App::draw_file_settings() {
    auto files = settings_.files;
    ImGui::Checkbox("Open the last song at the start", &files.reopen);
    ImGui::Checkbox("Keep the old file when a song is saved over it", &files.keep_previous);
    ImGui::SetItemTooltip("As \"song.previous.tracker\" beside it");
    const auto label = [](std::int32_t seconds) {
        return seconds == 0        ? std::string("Never")
               : seconds % 60 == 0 ? std::format("Every {} min", seconds / 60)
                                   : std::format("Every {} s", seconds);
    };
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
    if (ImGui::BeginCombo("Copy unsaved changes", label(files.autosave_seconds).c_str())) {
        for (const std::int32_t seconds : {0, 30, 60, 120, 300, 600}) {
            if (ImGui::Selectable(label(seconds).c_str(), seconds == files.autosave_seconds)) {
                files.set_autosave(seconds);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("The copies are offered at the next start after a crash");
    if (files != settings_.files) {
        settings_.files = files;
        autosave_.set_interval(std::chrono::seconds(files.autosave_seconds));
        store_settings();
    }
    ImGui::BeginDisabled(settings_.recent.empty());
    if (ImGui::Button("Forget the recent songs")) {
        settings_.recent.clear();
        store_settings();
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Empties the list in the menu. The files stay.");
    ImGui::SeparatorText("Template for new songs");
    if (ImGui::Button("Use this song")) {
        set_template();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!has_template());
    if (ImGui::Button("Delete the template")) {
        remove_template();
    }
    ImGui::EndDisabled();
    ImGui::TextUnformatted(has_template() ? "There is a template. The program begins with it too."
                                          : "There is no template.");
    ImGui::SeparatorText("All settings");
    if (ImGui::Button("Reset the settings...")) {
        ask_reset_ = true;
        ImGui::CloseCurrentPopup(); // The question comes when this dialog is closed.
    }
    ImGui::SetItemTooltip("Also shortcuts, colours and toolbars, but not the template");
}

void App::draw_reset_dialog() {
    if (!begin_dialog(reset_dialog)) {
        return;
    }
    ImGui::TextUnformatted("Reset all settings, shortcuts, colours and toolbars?");
    const bool reset = dialog_button("Reset", 1, false);
    ImGui::SameLine();
    if (dialog_button("Cancel", 2, true) || cancelled() || reset) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::SetItemDefaultFocus();
    ImGui::EndPopup();
    if (reset) {
        const auto sound = settings_.sound;
        Settings fresh;
        fresh.recent = std::move(settings_.recent);
        fresh.window.set_size(settings_.window.width, settings_.window.height);
        fresh.window.maximized = settings_.window.maximized; // It stays as it is.
        settings_ = std::move(fresh);
        use_settings();
        if (settings_.sound != sound) {
            session_.set_sound(settings_.sound);
        }
        store_settings();
        refocus();
    }
}

void App::open_theme() {
    choose_file(FileKind::open_theme, {}, [this](const std::filesystem::path& path) {
        const auto file = formats::read_file(path);
        auto read =
            read_theme({reinterpret_cast<const char*>(file.bytes.data()), file.bytes.size()});
        if (!file.error.empty()) {
            read = {ThemeBase::dark, std::nullopt, file.error};
        }
        if (!read.theme) {
            show_report("Can't open the theme", {read.error});
            return;
        }
        settings_.theme.base = read.base;
        settings_.theme.current() = *read.theme;
        session_.theme = *read.theme;
        store_settings();
        session_.message = "Opened " + editor::to_utf8(path.filename());
    });
}

void App::save_theme() {
    auto suggestion = std::filesystem::path("theme");
    suggestion += theme_extension;
    choose_file(FileKind::save_theme, suggestion, [this](const std::filesystem::path& chosen) {
        const auto path = with_extension(chosen, theme_extension);
        const auto written = write_theme(settings_.theme.base, settings_.theme.current());
        const auto error =
            formats::replace_file(path, std::as_bytes(std::span<const char>(written)));
        if (error.empty()) {
            session_.message = "Saved " + editor::to_utf8(path.filename());
        } else {
            show_report("Can't save the theme", {error});
        }
    });
}

void App::draw_color_settings() {
    auto& settings = settings_.theme;
    for (std::size_t i = 0; i < theme_count; ++i) {
        const auto base = static_cast<ThemeBase>(i);
        if (ImGui::RadioButton(info(base).label, settings.base == base)) {
            settings.base = base;
            session_.theme = settings.current();
            store_settings();
        }
        ImGui::SetItemTooltip("Each theme keeps the colours that you changed in it");
        ImGui::SameLine();
    }
    auto& theme = settings.current();
    ImGui::BeginDisabled(theme == original(settings.base));
    if (ImGui::Button("Reset")) {
        theme = original(settings.base);
        session_.theme = theme;
        store_settings();
    }
    ImGui::SetItemTooltip("Gives this theme its original colours");
    ImGui::EndDisabled();
    ImGui::SameLine();
    // Both close the dialog, which would cover what follows.
    if (ImGui::Button("Open...")) {
        ImGui::CloseCurrentPopup();
        open_theme();
    }
    ImGui::SameLine();
    if (ImGui::Button("Save as...")) {
        ImGui::CloseCurrentPopup();
        save_theme();
    }
    ImGui::BeginChild("colours", {0, 0}, ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
    constexpr std::array<const char*, static_cast<std::size_t>(ColorGroup::count)> groups{
        "Windows", "Pattern", "Timeline", "Modules and controllers", "Keyboard"};
    for (std::size_t group = 0; group < groups.size(); ++group) {
        ImGui::SeparatorText(groups.at(group));
        for (const auto& color : theme_colors()) {
            if (static_cast<std::size_t>(color.group) != group) {
                continue;
            }
            auto value = color.get(theme);
            if (edit_color(color.label, value, color.translucent)) {
                color.set(theme, value);
                session_.theme = theme;
                theme_changed_ = true;
            }
        }
    }
    ImGui::EndChild();
}

void App::draw_toolbar_settings() {
    const float unit = ImGui::GetFontSize();
    auto& settings = settings_.toolbars;
    if (ImGui::Checkbox("Show the floating toolbar", &settings.floating)) {
        store_settings();
    }
    constexpr std::array<const char*, toolbar_count> labels{"With the play buttons",
                                                            "Above the timeline", "Floating"};
    for (std::size_t i = 0; i < toolbar_count; ++i) {
        ImGui::PushID(static_cast<int>(i));
        ImGui::SeparatorText(labels.at(i));
        auto& written = settings.texts.at(i);
        if (edit_text("##text", written, unit * 34)) {
            toolbars_.at(i) = parse_toolbar(written);
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            store_settings();
        }
        ImGui::SameLine();
        const auto standard = default_toolbar(static_cast<ToolbarPlace>(i));
        ImGui::BeginDisabled(written == standard);
        if (ImGui::Button("Reset")) {
            written = standard;
            toolbars_.at(i) = parse_toolbar(written);
            store_settings();
        }
        ImGui::EndDisabled();
        std::string unknown;
        for (const auto& name : toolbars_.at(i).unknown) {
            unknown += (unknown.empty() ? "" : ", ") + name;
        }
        // Always a line, so that the rest doesn't move while somebody types.
        ImGui::PushStyleColor(ImGuiCol_Text, session_.theme.cursor);
        text(unknown.empty() ? unknown : "Unknown: " + unknown);
        ImGui::PopStyleColor();
        ImGui::PopID();
    }
    ImGui::SeparatorText("Names, separated by commas");
    ImGui::BeginChild("names", {0, 0}, ImGuiChildFlags_Borders);
    const auto line = [&](std::string_view name, const char* help) {
        text(std::string(name));
        ImGui::SameLine(unit * 14);
        ImGui::TextUnformatted(help);
    };
    line("<", "Adds what follows from the left");
    line(">", "Adds what follows from the right, the first at the edge");
    line("ctrl+o/Open", "Any shortcut, with a label if you like");
    for (const auto& name : toolbar_names()) {
        line(name.name, name.help);
    }
    ImGui::SeparatorText("Any action");
    for (std::size_t i = 0; i < action_count; ++i) {
        const auto& action = info(static_cast<Action>(i));
        line(action.id, action.label);
    }
    ImGui::EndChild();
}

void App::draw_interface_settings() {
    auto percent = static_cast<int>(settings_.scale * 100.0F + 0.5F);
    // Buttons, because a slider would change its own size while it moves.
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
    if (ImGui::InputInt("Text size in percent", &percent, 10, 50,
                        ImGuiInputTextFlags_EnterReturnsTrue)) {
        settings_.set_scale(static_cast<float>(percent) / 100.0F);
        store_settings();
    }
    auto window = settings_.window;
    const auto rate = [](std::int32_t value) {
        return value == 0 ? std::string("That of the screen") : std::format("{} per second", value);
    };
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12);
    if (ImGui::BeginCombo("Highest frame rate", rate(window.frame_rate).c_str())) {
        for (const std::int32_t value : {0, 120, 60, 30, 20}) {
            if (ImGui::Selectable(rate(value).c_str(), value == window.frame_rate)) {
                window.set_frame_rate(value);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip(
        "Fewer frames need less of the processor. The sound doesn't depend on it.");
    edit_number("Milliseconds for a double click", window.double_click,
                WindowSettings::min_double_click, WindowSettings::max_double_click,
                ImGui::GetFontSize() * 8);
    if (window != settings_.window) {
        settings_.window = window;
        store_settings();
    }
}

void App::draw_sound_settings() {
    const float unit = ImGui::GetFontSize();
    auto sound = settings_.sound;
    const auto driver_name = [](const std::string& name) {
        return name.empty() ? std::string("The best one") : name;
    };
    ImGui::SetNextItemWidth(unit * 20);
    if (ImGui::BeginCombo("Driver", driver_name(sound.driver).c_str())) {
        if (ImGui::Selectable(driver_name({}).c_str(), sound.driver.empty())) {
            sound.driver.clear();
        }
        for (const auto& name : drivers_) {
            if (ImGui::Selectable(name.c_str(), name == sound.driver)) {
                sound.driver = name;
            }
        }
        ImGui::EndCombo();
    }
    if (sound.driver != settings_.sound.driver) {
        sound.output.clear(); // Each driver has its own names for them.
        sound.input.clear();
        outputs_ = platform_.outputs(sound.driver);
        inputs_ = platform_.inputs(sound.driver);
    }
    ImGui::SetNextItemWidth(unit * 20);
    if (ImGui::BeginCombo("Sound output",
                          sound.output.empty() ? "The system's default" : sound.output.c_str())) {
        if (ImGui::Selectable("The system's default", sound.output.empty())) {
            sound.output.clear();
        }
        for (std::size_t i = 0; i < outputs_.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(outputs_[i].c_str(), outputs_[i] == sound.output)) {
                sound.output = outputs_[i];
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SetNextItemWidth(unit * 8);
    if (ImGui::BeginCombo("Rate of the sound", std::format("{} Hz", sound.sample_rate).c_str())) {
        for (const auto rate : SoundSettings::rates) {
            if (ImGui::Selectable(std::format("{} Hz", rate).c_str(), rate == sound.sample_rate)) {
                sound.set_sample_rate(rate);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip(
        "A song that plays stops when this changes. Exported files have a rate of "
        "their own.");
    ImGui::SetNextItemWidth(unit * 8);
    if (ImGui::BeginCombo("Buffer", std::format("{} frames", sound.buffer_frames).c_str())) {
        for (const std::uint32_t frames : {64U, 128U, 256U, 512U, 1024U, 2048U}) {
            if (ImGui::Selectable(std::format("{} frames", frames).c_str(),
                                  frames == sound.buffer_frames)) {
                sound.buffer_frames = frames;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SetNextItemWidth(unit * 20);
    if (ImGui::BeginCombo("Sound input", !sound.listen         ? "None"
                                         : sound.input.empty() ? "The system's default"
                                                               : sound.input.c_str())) {
        if (ImGui::Selectable("None", !sound.listen)) {
            sound.listen = false;
        }
        if (ImGui::Selectable("The system's default", sound.listen && sound.input.empty())) {
            sound.listen = true;
            sound.input.clear();
        }
        for (std::size_t i = 0; i < inputs_.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(inputs_[i].c_str(), sound.listen && inputs_[i] == sound.input)) {
                sound.listen = true;
                sound.input = inputs_[i];
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("For Input modules. The device is only used while the song has one. With "
                          "loudspeakers, a microphone can hear itself and howl.");
    if (sound != settings_.sound) {
        settings_.sound = sound;
        session_.set_sound(sound);
        store_settings();
    }
    ImGui::Separator();
    ImGui::PushTextWrapPos(0.0F);
    text(session_.sound_status());
    ImGui::PopTextWrapPos();
}

void App::draw_log() {
    if (ImGui::Button("Copy")) {
        std::string all;
        for (const auto& line : log_) {
            all += line + '\n';
        }
        ImGui::SetClipboardText(all.c_str());
    }
    ImGui::SetItemTooltip("Copies all lines, for a report about a problem");
    ImGui::SameLine();
    if (ImGui::Button("Clear")) {
        log_.clear();
    }
    ImGui::SameLine();
    ImGui::TextUnformatted("What you were told since the start, the latest first");
    ImGui::BeginChild("lines", {0, 0}, ImGuiChildFlags_Borders);
    ImGui::PushTextWrapPos(0.0F);
    for (auto line = log_.rbegin(); line != log_.rend(); ++line) {
        text(*line);
    }
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
}

void App::draw_midi_settings() {
    const float unit = ImGui::GetFontSize();
    auto sound = settings_.sound;
    auto& midi = sound.midi;
    if (ImGui::Checkbox("Listen to every device", &midi.every_device) && !midi.every_device &&
        std::ranges::all_of(midi.devices, [](const auto& device) { return device.port.empty(); })) {
        // Begin with what is there, so that the devices don't fall silent.
        std::size_t used = 0;
        for (const auto& port : midi_inputs_) {
            if (used < midi.devices.size() && !midi.listens_to(port)) {
                midi.devices.at(used++).port = port;
            }
        }
    }
    const auto choose_port = [&](const char* label, std::string& port) {
        const auto shown = port.empty() ? std::string("No device") : port;
        if (!ImGui::BeginCombo(label, shown.c_str())) {
            return;
        }
        if (ImGui::Selectable("No device", port.empty())) {
            port.clear();
        }
        for (std::size_t number = 0; number < midi_inputs_.size(); ++number) {
            ImGui::PushID(static_cast<int>(number));
            if (ImGui::Selectable(midi_inputs_[number].c_str(), midi_inputs_[number] == port)) {
                port = midi_inputs_[number];
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    };
    ImGui::BeginDisabled(midi.every_device);
    for (std::size_t i = 0; i < midi.devices.size(); ++i) {
        auto& device = midi.devices.at(i);
        ImGui::PushID(static_cast<int>(i));
        ImGui::SetNextItemWidth(unit * 20);
        choose_port("##port", device.port);
        ImGui::SameLine();
        edit_channel("##channel", device.channel);
        ImGui::PopID();
    }
    ImGui::EndDisabled();
    ImGui::SeparatorText("Notes");
    edit_channel("Play the selected module", midi.note_channel);
    edit_number("Octaves up", midi.octaves, -editor::MidiSettings::max_octaves,
                editor::MidiSettings::max_octaves, unit * 8);
    ImGui::Checkbox("Always play with full velocity", &midi.ignore_velocity);
    ImGui::SeparatorText("Sync");
    ImGui::SetNextItemWidth(unit * 20);
    choose_port("Follow the clock of", midi.sync_port);
    ImGui::SetItemTooltip("The properties of the song say what the device can do with it");
    if (session_.status().follows_clock) {
        text(std::format("The clock runs at about {} BPM.", session_.status().bpm));
    }
    if (sound != settings_.sound) {
        settings_.sound = sound;
        session_.set_sound(sound);
        store_settings();
    }
    ImGui::Separator();
    std::string names;
    for (const auto& port : platform_.open_midi_inputs()) {
        names += (names.empty() ? "" : ", ") + port;
    }
    ImGui::PushTextWrapPos(0.0F);
    text(names.empty() ? "No device is in use." : "In use: " + names);
    ImGui::PopTextWrapPos();
}

void App::draw_help_dialog() {
    if (!begin_dialog(help_dialog)) {
        return;
    }
    const float unit = ImGui::GetFontSize();
    if (ImGui::BeginTabBar("topics")) {
        for (const auto& topic : help_topics()) {
            if (!ImGui::BeginTabItem(topic.title)) {
                continue;
            }
            ImGui::BeginChild(topic.title, {unit * 42, unit * 20}, ImGuiChildFlags_NavFlattened);
            ImGui::PushTextWrapPos(0.0F);
            auto rest = topic.text;
            while (!rest.empty()) {
                const auto end = std::min(rest.find('\n'), rest.size());
                text(help_text(rest.substr(0, end), settings_.shortcuts));
                ImGui::Spacing();
                rest.remove_prefix(std::min(end + 1, rest.size()));
            }
            ImGui::PopTextWrapPos();
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::TextUnformatted("The settings list all shortcuts.");
    if (dialog_button("Close", 1, true) || cancelled()) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void App::draw_about_dialog() {
    if (!begin_dialog(about_dialog)) {
        return;
    }
    const float unit = ImGui::GetFontSize();
    // The name is a placeholder until the project has one.
    ImGui::TextUnformatted("Tracker " TRACKER_VERSION);
    ImGui::TextUnformatted("A modular synthesizer with patterns, inspired by SunVox. It is an "
                           "independent project,\nand SunVox's author doesn't endorse it.");
    if (ImGui::BeginTabBar("texts")) {
        for (const auto& [name, contents] : {std::pair{"Licence", licence_text()},
                                             std::pair{"Others' work", third_party_text()}}) {
            if (ImGui::BeginTabItem(name)) {
                ImGui::BeginChild(name, {unit * 46, unit * 22}, ImGuiChildFlags_Borders);
                ImGui::PushTextWrapPos(0.0F);
                ImGui::TextUnformatted(contents.data(), contents.data() + contents.size());
                ImGui::PopTextWrapPos();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();
    }
    if (dialog_button("Close", 1, true) || cancelled()) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void App::draw_settings_dialog() {
    if (!begin_dialog(settings_dialog)) {
        rebinding_ = Action::count;
        return;
    }
    const float unit = ImGui::GetFontSize();
    const bool was_rebinding = rebinding_ != Action::count;
    // Every page has the same size, so that the tabs and the button stay in place.
    if (ImGui::BeginTabBar("pages")) {
        const auto page = [&](const char* name, auto draw) {
            // Another page would end the choice of a key without a word.
            ImGui::BeginDisabled(was_rebinding);
            const bool open = ImGui::BeginTabItem(name);
            ImGui::EndDisabled();
            if (open) {
                ImGui::BeginChild(name, {unit * 42, unit * 28}, ImGuiChildFlags_NavFlattened);
                draw();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
        };
        page("Songs", [this] { draw_file_settings(); });
        page("Interface", [this] { draw_interface_settings(); });
        page("Colours", [this] { draw_color_settings(); });
        page("Toolbars", [this] { draw_toolbar_settings(); });
        page("Sound", [this] { draw_sound_settings(); });
        page("Recording", [this] { draw_record_settings(); });
        page("MIDI", [this] { draw_midi_settings(); });
        page("Shortcuts", [this] { draw_shortcuts(); });
        page("Log", [this] { draw_log(); });
        ImGui::EndTabBar();
    }
    // Escape may have closed a list or the picker of a colour just now.
    if (ImGui::Button("Close") ||
        (!was_rebinding && !nested_popup_ && ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
        ImGui::CloseCurrentPopup();
    }
    nested_popup_ = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    ImGui::EndPopup();
}

void App::draw_shortcuts() {
    const float unit = ImGui::GetFontSize();
    auto& shortcuts = settings_.shortcuts;
    const bool was_rebinding = rebinding_ != Action::count;
    if (was_rebinding) {
        const auto chord = any_chord_pressed();
        if (chord != 0) {
            if (chord != ImGuiKey_Escape) {
                shortcuts.set(rebinding_, rebinding_place_, chord == ImGuiKey_Delete ? 0 : chord);
                store_settings();
            }
            rebinding_ = Action::count;
        }
    }
    ImGui::BeginDisabled(was_rebinding);
    for (const auto& [label, preset] : {std::pair{"Like SunVox", KeyPreset::sunvox},
                                        std::pair{"Alternative", KeyPreset::alternative}}) {
        if (ImGui::RadioButton(label, shortcuts.preset() == preset) &&
            shortcuts.preset() != preset) {
            set_shortcuts(preset);
        }
        ImGui::SetItemTooltip("Replaces all shortcuts, also those that you changed");
        ImGui::SameLine();
    }
    if (ImGui::Button("Reset")) {
        set_shortcuts(shortcuts.preset());
    }
    ImGui::EndDisabled();
    ImGui::BeginChild("shortcuts", {unit * 40, unit * 20}, ImGuiChildFlags_Borders,
                      was_rebinding ? ImGuiWindowFlags_NoNav : ImGuiWindowFlags_None);
    constexpr std::array contexts{"Everywhere", "What is selected", "Pattern", "Timeline",
                                  "Modules"};
    for (std::size_t context = 0; context < contexts.size(); ++context) {
        ImGui::SeparatorText(contexts[context]);
        for (std::size_t i = 0; i < action_count; ++i) {
            const auto& action = info(static_cast<Action>(i));
            if (static_cast<std::size_t>(action.context) != context) {
                continue;
            }
            ImGui::PushID(static_cast<int>(i));
            for (std::size_t place = 0; place < Chords{}.size(); ++place) {
                ImGui::PushID(static_cast<int>(place));
                const auto chord = chord_text(shortcuts[action.action][place]);
                const char* const shown = rebinding_ == action.action && rebinding_place_ == place
                                              ? "Press a key..."
                                          : chord.empty() ? "none"
                                                          : chord.c_str();
                if (ImGui::Button(shown, {unit * 11, 0}) && !was_rebinding) {
                    rebinding_ = action.action;
                    rebinding_place_ = place;
                }
                ImGui::PopID();
                ImGui::SameLine();
            }
            ImGui::TextUnformatted(action.label);
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    ImGui::TextUnformatted(
        "While choosing a key, Delete removes the shortcut and Escape keeps it.");
}

} // namespace tracker::app
