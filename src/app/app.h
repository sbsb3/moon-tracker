#pragma once

#include "app/layout.h"
#include "app/pattern_tools.h"
#include "app/platform.h"
#include "app/session.h"
#include "app/settings.h"
#include "app/toolbar.h"
#include "app/views.h"
#include "editor/autosave.h"
#include "editor/export.h"

#include <imgui.h>

#include <array>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace tracker::app {

/// The whole interface. It needs a Dear ImGui context, but knows neither windows nor devices, so
/// that tests can run it.
class App {
public:
    /// Settings and autosaved songs live in `folder`.
    App(Platform& platform, std::filesystem::path folder);
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    /// Draws one frame, between ImGui::NewFrame() and ImGui::Render().
    void frame();
    /// Call it before ImGui::NewFrame(). `display_scale` is what the system asks for.
    void apply_style(float display_scale);

    /// What the program begins with: the last song, if the settings ask for it, or else the
    /// template, if there is one. Call it if the user hasn't named a song.
    void start();
    /// Opens a song at once, without asking about unsaved changes.
    void open(const std::filesystem::path& path);
    /// Asks about unsaved changes first.
    void request_open(const std::filesystem::path& path);
    void request_quit();
    [[nodiscard]] bool finished() const noexcept { return finished_; }

    /// Actions on a selection concern the panel with the focus, or else the pattern.
    void perform(Action action);
    void set_shortcuts(KeyPreset preset);

    [[nodiscard]] Session& session() noexcept { return session_; }
    [[nodiscard]] const Settings& settings() const noexcept { return settings_; }
    [[nodiscard]] std::string window_title() const;
    /// Keeps the size of the window for the next start. That of a maximized one isn't used.
    void keep_window(std::int32_t width, std::int32_t height, bool maximized);
    /// What the user was told, the latest last.
    [[nodiscard]] const std::deque<std::string>& log() const noexcept { return log_; }

private:
    void draw_panels();
    /// The one with the play buttons, between the pattern and the middle.
    void draw_upper_toolbar(Area area, bool with_menu);
    /// The one with the clock, above the timeline.
    void draw_lower_toolbar(Area area);
    /// The background of a toolbar, or the bar beside the controllers. Both can be dragged: then it
    /// returns the wanted position.
    std::optional<float> draw_divider(const char* id, Area area, bool vertical);
    /// Draws what the user wants there and what fits, and returns the space that is left between
    /// the items from both sides: at least `reserved`, if there is that much at all.
    Area draw_toolbar(ToolbarPlace place, Area area, float reserved = 0);
    void draw_floating_toolbar();
    [[nodiscard]] float toolbar_width(const ToolbarItem& item) const;
    void draw_toolbar_item(const ToolbarItem& item);
    /// A button for an action, with its icon if it has one and there is no other label.
    void draw_action_button(Action action, const std::string& label);
    /// What a button does now. `Action::count` for nothing.
    [[nodiscard]] Action toolbar_action(const ToolbarItem& item) const;
    void perform_from_toolbar(Action action);
    void draw_module_load();
    [[nodiscard]] std::string load_text() const;
    void draw_volume(float width);
    void draw_level(ImVec2 size);
    void draw_messages();
    [[nodiscard]] float messages_width() const;

    /// The menu that is open, if any.
    void draw_menu();
    void draw_main_menu();
    void draw_panel_menu(Panel panel);
    void draw_layout_menu();
    /// The settings for recording, for a menu or a dialog.
    void draw_record_settings();
    void draw_pattern_menu();
    /// All actions of a context.
    void draw_actions(Context context);
    /// Those for what is selected in a panel.
    void draw_selection_actions(Panel panel);
    void perform_selection(Action action, Panel panel);

    void resize_keyboard(std::int32_t steps);
    void set_layout(const Arrangement& layout);
    /// Goes back to the panel that had the focus last, or to the first one if that is hidden.
    void refocus();
    void draw_dialogs();
    void draw_new_dialog();
    void draw_unsaved_dialog();
    void draw_report_dialog();
    void draw_path_dialog();
    void draw_export_dialog();
    void draw_settings_dialog();
    void draw_file_settings();
    void draw_interface_settings();
    void draw_color_settings();
    void draw_toolbar_settings();
    void draw_sound_settings();
    void draw_log();
    void draw_midi_settings();
    void draw_reset_dialog();
    void draw_shortcuts();
    void draw_properties_dialog();
    void draw_pattern_dialog();
    void draw_module_dialog();
    void draw_midi_dialog();
    void draw_quit_dialog();
    void draw_help_dialog();
    void draw_about_dialog();
    void draw_recovery_dialog();
    void menu_item(Action action, bool enabled = true, bool checked = false);
    void handle_shortcuts();
    /// Performs the action of a chord that was pressed, if it belongs to one of the contexts.
    bool run_shortcut(std::initializer_list<Context> contexts);

    /// Runs `next` now, or once the user has saved or given up the changes.
    void unless_unsaved(std::function<void()> next);
    void save(std::function<void()> next);
    void save_as(std::function<void()> next);
    bool save_to(const std::filesystem::path& path);
    /// Beside the song's file, or in our own folder if it has none.
    void save_backup();
    void merge(const std::filesystem::path& path);
    void export_midi();
    void new_song(bool from_template);
    [[nodiscard]] std::filesystem::path template_file() const;
    [[nodiscard]] bool has_template() const;
    void set_template();
    void remove_template();
    void draw_template_items();
    /// Shows the system's dialog, or asks for a path if there is none.
    void choose_file(FileKind kind, const std::filesystem::path& suggestion,
                     std::function<void(const std::filesystem::path&)> done);
    void show_report(std::string title, std::vector<std::string> lines);
    [[nodiscard]] static std::vector<std::string>
    lines_of(const std::vector<formats::ImportIssue>& issues);
    void opened(const std::string& name, const editor::Document::OpenResult& result);
    void add_module_file(const std::filesystem::path& path);
    void save_module();
    void open_brush();
    void save_brush();
    void draw_brush_menu();
    void store_settings();
    void add_to_log(const std::string& line);
    /// Notices new messages.
    void update_log();
    /// Gives the settings to everything that has a copy of them.
    void use_settings();
    void open_theme();
    void save_theme();

    Platform& platform_;
    std::filesystem::path folder_;
    Settings settings_;
    std::array<Toolbar, toolbar_count> toolbars_; ///< From the settings.
    Session session_;
    editor::Autosave autosave_;
    std::unique_ptr<editor::Export> export_;
    editor::ExportSettings export_settings_;

    PatternView pattern_view_;
    PatternTools pattern_tools_;
    TimelineView timeline_view_;
    GraphView graph_view_;
    ModuleView module_view_;
    KeyboardView keyboard_view_;
    ThereminView theremin_view_;
    float grab_ = 0.0F; ///< Where in a divider the mouse holds it.
    Panel last_focused_ = Panel::pattern;
    Panel menu_ = Panel::none;               ///< Whose menu is open; `none` for the main menu.
    std::optional<ImVec2> menu_position_;    ///< Where the mouse opened it, if it did.
    bool popup_was_open_ = false;            ///< At the end of the last frame.
    ImVec2 menu_size_;                       ///< In the last frame.
    std::array<Area, panel_count> places_{}; ///< Of the panels. The first is the main button's.

    bool finished_ = false;
    bool ask_new_ = false;
    bool ask_unsaved_ = false;
    std::function<void()> after_unsaved_;
    bool show_report_ = false;
    std::string report_title_;
    std::vector<std::string> report_;
    bool ask_path_ = false;
    std::string typed_path_;
    std::function<void(const std::filesystem::path&)> after_path_;
    bool ask_export_ = false;
    bool show_properties_ = false;
    bool show_settings_ = false;
    bool nested_popup_ = false;  ///< Whether the settings had one open in the last frame.
    bool theme_changed_ = false; ///< It isn't stored yet.
    bool ask_reset_ = false;
    std::vector<std::string> drivers_;
    std::vector<std::string> outputs_;
    std::vector<std::string> inputs_;
    std::vector<std::string> midi_inputs_;
    bool ask_quit_ = false;
    bool show_help_ = false;
    bool show_about_ = false;
    std::deque<std::string> log_;
    std::string logged_message_; ///< The one that was shown last.
    std::string logged_sound_;
    Action rebinding_ = Action::count;
    std::size_t rebinding_place_ = 0;
    std::vector<std::filesystem::path> leftovers_;
    bool ask_recovery_ = false;
};

} // namespace tracker::app
