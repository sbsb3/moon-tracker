#pragma once

#include "app/session.h"
#include "app/shortcuts.h"
#include "editor/adsr.h"
#include "editor/analyser.h"
#include "editor/curves.h"
#include "editor/frame_view.h"
#include "editor/instrument.h"
#include "editor/module_tools.h"
#include "editor/module_types.h"
#include "editor/time_grid.h"
#include "formats/sound.h"

#include <imgui.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

/// The panels of the window. Each draws itself in the current window and handles the mouse and the
/// keys that can't be changed; `perform` handles the actions of its context.
namespace tracker::app {

class PatternView {
public:
    void draw(Session& session, ImVec2 size);
    void perform(Session& session, Action action);
    /// The settings of the header, for the menu.
    static void draw_settings(Session& session);
    /// Name, size, icon and colours of the selected pattern.
    static void draw_properties(Session& session);
    /// Writes notes and digits at the cursor, whatever has the focus.
    void type(Session& session);

private:
    static void draw_header(Session& session);
    void handle_keys(Session& session, const core::Pattern& pattern);
    void move(Session& session, std::int32_t tracks, std::int64_t lines, bool select);
    void draw_cells(Session& session, const core::Pattern& pattern);
    /// Where the mouse is while it draws.
    struct Stroke {
        std::uint32_t track = 0;
        std::uint32_t line = 0;
        double level = 0.0; ///< Place between the edges of the track, from 0 to 1.
        editor::Field field = editor::Field::note;

        bool operator==(const Stroke&) const = default;
    };
    /// Uses the drawing tool from where the mouse was last to where it is now.
    void draw_stroke(Session& session, const Stroke& to);
    /// The actions that play cells or use the brush.
    static void perform_brush(Session& session, const core::Pattern& pattern, Action action);
    void perform_tool(Session& session, const core::Pattern& pattern, Action action);
    /// Makes the block between the two corners the selected one.
    void select(Session& session, const Session::Cursor& anchor);

    std::vector<std::pair<ImGuiKey, std::uint8_t>> keys_down_; ///< With the notes they play.
    std::optional<Session::Cursor> anchor_;                    ///< Where the selection began.
    std::optional<Session::Cursor> begin_;                     ///< Set by "begin selection".
    std::size_t begin_slot_ = 0;                               ///< The pattern that it's in.
    std::uint32_t first_track_ = 0;
    std::int64_t top_line_ = 0;
    std::optional<Stroke> stroke_;  ///< The last one since the mouse button went down.
    std::uint32_t stroke_line_ = 0; ///< Where it went down.
    // Finding them takes too long to do it in every frame.
    std::vector<editor::LineMark> marks_;
    std::uint64_t marks_version_ = 0; ///< Of the song.
    std::uint32_t marks_song_ = 0;    ///< See Session::songs.
    std::size_t marks_slot_ = 0;
    bool panned_ = false; ///< Since the mouse button went down.
    ImVec2 pan_;          ///< Moved with the mouse, but not by a whole line or track yet.
};

/// What a drag with the left mouse button does on the timeline or among the modules.
struct CanvasDrag {
    enum class Kind : std::uint8_t { none, objects, frame, view };
    Kind kind = Kind::none;
    bool moved = false;   ///< Far enough to be a drag and not a click.
    std::size_t slot = 0; ///< The object that is held.
    ImVec2 start;         ///< The place in the object, or the first corner of the frame.
};

class TimelineView {
public:
    void draw(Session& session, ImVec2 size);
    void perform(Session& session, Action action);
    /// The settings of the header, for the menu.
    void draw_settings(Session& session);

private:
    /// Where the parts of the song are on the screen. "Along" is the direction of time.
    struct Mapping;

    void draw_header(Session& session);
    static void draw_grid(Session& session);
    void draw_canvas(Session& session);
    void use_mouse(Session& session, const Mapping& map);
    void draw_background(const Session& session, const Mapping& map) const;
    static void draw_patterns(const Session& session, const Mapping& map);
    void handle_keys(Session& session);
    /// Moves the cursor of the timeline with the keyboard. False if no key is for it.
    static bool move_cursor(Session& session);
    /// Selects the nearest pattern in a direction of the song, or adds it to the selection.
    static void go(Session& session, int lines, int rows, bool add);
    /// Scrolls to the selected pattern or the cursor if they have changed.
    void show(const Session& session, float length);
    void add_pattern(Session& session, std::int32_t x, std::int32_t y);
    void paste(Session& session);

    float line_width_ = 4.0F;                          ///< Pixels per line, before scaling.
    float scroll_x_ = 0.0F;                            ///< In lines.
    float scroll_y_ = 0.0F;                            ///< In units of the song.
    std::int32_t shown_cursor_ = 0;                    ///< The cursor last scrolled to.
    std::size_t shown_ = static_cast<std::size_t>(-1); ///< The pattern last scrolled to.
    CanvasDrag drag_;
};

/// Lets a module that sends values move a controller of another one, or takes that link away.
void toggle_controller_link(Session& session, std::size_t from, std::size_t to,
                            std::int32_t controller);

class GraphView {
public:
    void draw(Session& session, ImVec2 size);
    void perform(Session& session, Action action);
    /// Makes all modules visible in the next frame, also those of hidden layers.
    void show_all() { song_ = 0; }
    /// What can be chosen in the menu only.
    void draw_settings(Session& session);
    /// Name, colour, size and layer. All but the name are for every selected module.
    static void draw_properties(Session& session);

private:
    static void draw_midi_notes(Session& session);
    static void draw_midi_output(Session& session);
    static constexpr std::size_t nothing = static_cast<std::size_t>(-1);

    void draw_header(Session& session);
    void draw_canvas(Session& session);
    /// The latest sound of a module, behind its name.
    void draw_picture(Session& session, ModulePicture picture, std::size_t slot, ImVec2 from,
                      ImVec2 to, ImU32 color);
    static void draw_wave(Session& session, ModulePicture picture, std::size_t slot, ImVec2 from,
                          ImVec2 to, ImU32 color);
    static void draw_stereo(Session& session, std::size_t slot, ImVec2 from, ImVec2 to,
                            ImU32 color);
    void draw_spectrum(Session& session, std::size_t slot, ImVec2 from, ImVec2 to, ImU32 color);
    static void draw_grid(const Session& session, ImVec2 origin, ImVec2 corner, ImVec2 zero,
                          float zoom);
    /// Whether a module is drawn. Selected ones always are.
    [[nodiscard]] bool visible(const Session& session, std::size_t slot) const;
    /// Makes all modules visible.
    void fit(const Session& session, ImVec2 area);
    void draw_add_menu(Session& session);
    void add(Session& session, const editor::ModuleType& type);
    /// A list of all modules, from which one can be chosen by typing a part of its name.
    void draw_find_menu(Session& session);
    /// Writes the values of the current module's controllers at the cursor.
    static void write_controllers(Session& session);
    void handle_keys(Session& session);
    static void toggle_link(Session& session, std::size_t from, std::size_t to);
    /// The receiver of the connection that is being made is known. Asks for its controller, if the
    /// link should lead to one.
    void end_link(Session& session, std::size_t to);
    /// The list of these controllers.
    void draw_target_menu(Session& session);
    void paste(Session& session);
    /// Selects the nearest module in a direction, or adds it to the selection.
    void go(Session& session, int dx, int dy, bool add) const;

    float zoom_ = 1.0F;
    ImVec2 center_{512.0F, 512.0F};
    std::uint32_t song_ = 0; ///< The one that the view was made to fit; see Session::songs.
    CanvasDrag drag_;
    std::size_t link_from_ = nothing; ///< Set while a connection is being made.
    bool link_by_keys_ = false;
    bool link_to_controller_ = false;
    /// What the list of controllers is for.
    struct WantedTarget {
        std::size_t from = nothing;
        std::size_t to = nothing;
        std::uint32_t song = 0;                                          ///< See Session::songs.
        std::vector<std::pair<std::int32_t, std::string>> controllers{}; ///< Numbers and names.
    };
    WantedTarget target_;
    bool open_target_menu_ = false;
    std::uint32_t hidden_layers_ = 0; ///< One bit for each. Not a part of the song.
    bool open_add_menu_ = false;
    bool open_find_menu_ = false;
    std::string wanted_;           ///< Typed into one of these menus.
    std::optional<ImVec2> add_at_; ///< Where the new module goes, or beside the output.
    editor::Analyser analyser_{engine::Signals::kept_frames};
};

class ModuleView {
public:
    void draw(Session& session, Platform& platform, ImVec2 size);
    /// What can be done with the controller that was used last.
    void draw_menu(Session& session);
    /// The contents of the window that gives this controller to a MIDI controller.
    void draw_midi(Session& session);

private:
    /// The modules that send values, and which of them move this controller.
    static void draw_movers(Session& session, const modules::ControllerInfo& info);
    /// The controller that was used last, if it still exists.
    const modules::ControllerInfo* current_controller(Session& session);
    /// A controller as it is drawn: a bar with its number, name and value.
    struct Bar {
        std::string number{};
        std::string name{};
        std::string value{};
        std::string hex{}; ///< The value in patterns.
        std::int32_t min = 0;
        std::int32_t max = 0;
        ImU32 color = 0;
        std::span<const std::string> choices{}; ///< The names of all values, if they have some.
    };
    struct BarUse {
        bool changed = false;
        bool pressed = false; ///< With the mouse, in this frame.
        bool current = false; ///< It has the focus of the keyboard, or was clicked.
        bool menu = false;    ///< A right click asks for it.
    };
    /// How a controller with this value looks. `names` are those of its values, if they have some.
    [[nodiscard]] static Bar controller_bar(const modules::ControllerInfo& info, std::int32_t value,
                                            std::span<const std::string> names, ImU32 color);
    /// Lets the user change a value. The bar takes the whole width.
    BarUse draw_bar(Session& session, const Bar& bar, std::int32_t& value);
    /// Sets a controller, and writes the value to the pattern as well if `to_pattern` is set.
    void change(Session& session, std::size_t index, std::int32_t value, bool to_pattern);
    void draw_controllers(Session& session, const core::Module& module);
    /// A controller's value, or the one that MIDI has just given it.
    [[nodiscard]] static std::int32_t shown_value(const Session& session,
                                                  const core::Module& module,
                                                  const modules::ControllerInfo& info);
    /// The envelopes that ADSR and FMX set with controllers; see editor/adsr.h.
    void draw_adsr(Session& session, const core::Module& module);
    /// Lets the mouse move the ends of the stages.
    void draw_adsr_picture(Session& session, editor::AdsrEnvelope& envelope);
    /// The spectrum of a SpectraVoice, and a table of its harmonics.
    void draw_harmonics(Session& session, const core::Module& module);
    /// Lets the mouse move, add and remove harmonics. True if it has added or removed one.
    bool draw_spectrum(Session& session, editor::Harmonics& harmonics);
    /// The curves of modules that have some; see editor/curves.h.
    void draw_curves(Session& session, const core::Module& module);
    /// Lets the mouse draw. True if it has changed the values.
    bool draw_curve(Session& session, const editor::CurveInfo& info, editor::CurveValues& values);
    /// What a MultiCtl changes in the modules that it is linked to.
    void draw_targets(Session& session, const core::Module& module);
    /// The song inside a MetaModule, and the controllers that a user defines.
    void draw_song_inside(Session& session, Platform& platform, const core::Module& module);
    void load_song_inside(Session& session, std::size_t slot, const ChosenFile& file);
    /// The type of a module of the song, or null. Reading it from the data takes too long to do it
    /// in every frame.
    const editor::ModuleType* type_of(Session& session, std::size_t slot);
    /// The file of a Vorbis player.
    void draw_vorbis_file(Session& session, Platform& platform, const core::Module& module);
    void draw_samples(Session& session, Platform& platform, const core::Module& module);
    /// Lets the mouse select frames, zoom and scroll.
    void draw_waveform(const Theme& theme, const editor::Sample& sample);
    /// Zooms and scrolls by keyboard.
    void draw_waveform_view(Session& session, std::size_t frames);
    /// The module inside a Sampler that every note goes through.
    void draw_effect(Session& session, Platform& platform, const core::Module& module);
    void load_effect(Session& session, std::size_t slot, const ChosenFile& file);
    /// Reads it again if it has changed.
    void read_effect(Session& session, const core::Module& module);
    /// What belongs to all samples of a Sampler: which note plays which, envelopes and vibrato.
    void draw_instrument(Session& session, const core::Module& module);
    void draw_note_samples(Session& session, const core::Module& module);
    void draw_envelopes(Session& session, const core::Module& module);
    /// Lets the mouse move, add and remove points. True if it has added or removed one.
    bool draw_envelope(Session& session, editor::Envelope& envelope);
    /// A list of the controllers that an envelope can move. True if another one was chosen.
    bool choose_effect_controller(editor::Envelope& envelope) const;
    /// What a level in an envelope means for the controller that it moves.
    [[nodiscard]] std::string effect_level(const editor::Envelope& envelope,
                                           std::int32_t level) const;
    void load_sound(Session& session, std::size_t slot, std::size_t number, const ChosenFile& file);
    void store_sound(Session& session, std::size_t slot, std::size_t number, formats::Sound sound);
    /// Asks for the format of a file that isn't recognized.
    void draw_raw_sound(Session& session);

    struct KnownType {
        std::uint64_t version = 0;
        std::vector<core::ModuleData> data;    ///< What it was read from.
        std::vector<std::int32_t> controllers; ///< Those, too, if ranges depend on them.
        std::optional<editor::ModuleType> type;
    };
    std::size_t controller_ = 0;        ///< Used last, for the menu.
    std::size_t controller_module_ = 0; ///< To which it belongs, or 0 for none.
    std::uint32_t controller_song_ = 0; ///< See Session::songs.
    bool type_value_ = false;           ///< The next frame begins typing that controller's value.
    ImGuiID typing_ = 0;                ///< The bar in which a number is being typed.
    std::map<std::size_t, KnownType> types_; ///< By slot, only for types that depend on the module.
    std::uint32_t types_song_ = 0;           ///< See Session::songs.
    /// The song inside the selected module, with the types of its modules.
    struct SongInside {
        std::uint32_t song = 0;
        std::size_t module = 0;
        std::uint64_t version = 0;
        std::vector<core::ModuleData> data;
        std::optional<core::Project> project;
        std::vector<std::optional<editor::ModuleType>> types;
    };
    std::optional<SongInside> inside_;
    /// The effect inside the selected Sampler.
    struct EffectInside {
        std::uint32_t song = 0;
        std::size_t module = 0;
        std::vector<std::byte> file; ///< Empty if there is none.
        std::optional<core::Module> effect;
        std::optional<editor::ModuleType> type;
    };
    std::optional<EffectInside> effect_;
    std::size_t curve_module_ = 0;                               ///< To which the next ones belong.
    std::uint32_t curve_song_ = 0;                               ///< See Session::songs.
    std::int32_t curve_ = 0;                                     ///< If the module has several.
    std::int32_t point_ = 0;                                     ///< The selected one.
    std::optional<std::size_t> line_from_;                       ///< Where a line begins.
    std::optional<std::pair<std::size_t, std::int32_t>> stroke_; ///< Where the mouse was last.
    std::int32_t envelope_ = 0;                                  ///< An editor::EnvelopeKind.
    std::int32_t envelope_point_ = 0;                            ///< The selected one.
    std::int32_t envelope_ticks_ = 0; ///< How many are shown. Stays while a point is dragged.
    std::optional<ImVec2> grab_;      ///< From the dragged point or harmonic to the mouse.
    std::int32_t adsr_ = 0;           ///< If the module has several envelopes with controllers.
    std::optional<std::pair<std::size_t, std::size_t>> adsr_used_; ///< Its slot and controller.
    editor::AdsrHandle adsr_handle_{}; ///< The dragged one, if there is a `grab_`.
    float adsr_hold_ = 0.0F;      ///< See editor::adsr_hold(). Both stay while a point is dragged.
    float adsr_shown_ = 1.0F;     ///< In milliseconds.
    std::int32_t harmonic_ = 0;   ///< The selected one.
    ImGuiID harmonic_field_ = 0;  ///< The field of the table that had the focus last.
    bool widening_ = false;       ///< The mouse changes the width of a harmonic.
    std::int32_t first_note_ = 0; ///< Those that get another sample.
    std::int32_t last_note_ = static_cast<std::int32_t>(editor::instrument_notes) - 1;
    struct RawSound {
        std::size_t slot = 0;
        std::size_t number = 0; ///< Of the sample.
        std::uint32_t song = 0; ///< See Session::songs.
        std::vector<std::byte> bytes;
        bool open = false; ///< The dialog has been opened.
    };
    std::optional<RawSound> raw_;
    formats::RawFormat raw_format_; ///< Kept for the next file.
    std::int32_t sample_ = 0;
    std::int32_t from_ = 0; ///< The selected frames.
    std::int32_t to_ = 0;
    editor::FrameView view_; ///< Which frames are shown.
    // Reading a sample takes too long to do it in every frame.
    std::uint64_t version_ = static_cast<std::uint64_t>(-1);
    const core::Project* project_ = nullptr;
    std::uint32_t song_ = 0; ///< See Session::songs.
    std::size_t module_ = 0;
    std::int32_t cached_sample_ = -1;
    std::optional<editor::Sample> cache_;
    std::vector<std::pair<float, float>> peaks_; ///< Lowest and highest value by column.
    editor::FrameRange peaks_range_;             ///< The frames of the columns.
};

class KeyboardView {
public:
    /// From only a row of keys to one with their names, which are too wide to show all.
    /// The height for a size from 1 to Settings::max_keyboard_size.
    [[nodiscard]] static float height(std::int32_t size);
    /// Shows all ten octaves, or else those around the current one. Returns by how much the user
    /// wants to change its size.
    std::int32_t draw(Session& session, ImVec2 area, std::int32_t size);

private:
    void draw_keys(Session& session, ImVec2 area, std::int32_t size);

    std::uint8_t pressed_ = 0; ///< With the mouse.
    float scroll_ = 0.0F;      ///< In white keys.
    std::int32_t octave_ = -1; ///< The one last scrolled to.
    float shown_ = 0.0F;       ///< How many white keys were visible then.
};

/// A window with a field to play in: from left to right for the pitch, and upwards for the volume.
class ThereminView {
public:
    void draw(Session& session);

private:
    void draw_field(Session& session, ImVec2 size);

    std::int32_t octaves_ = 2;
    std::int32_t pitch_ = 0; ///< Where the keyboard is, in 1/256 semitones above C0.
    std::int32_t velocity_ = 192;
    bool by_mouse_ = false; ///< Who plays the note that sounds.
    bool by_key_ = false;
};

/// Said when a pattern was split where that can be heard.
inline constexpr const char* slice_warning =
    "Notes that sound there now end at the cut, or effects name lines that have moved";

/// Begins a panel's contents: marks it as the focused one if the current window or one inside it
/// has the focus, and notes where the contents are.
void track_focus(Session& session, Panel panel);
/// Whether keys are for the panels, and not for a menu or a dialog.
[[nodiscard]] bool has_keys(const Session& session);
/// Moves the focus to the next window if that was asked for.
void take_focus(Session& session, Panel panel);
/// The least height of a panel, for two lines of contents.
[[nodiscard]] float least_panel_height();
/// Whether a panel of this size has room for its header. Its menu has the same functions.
[[nodiscard]] bool has_header(ImVec2 size);
/// Begins the line above a panel's contents: the title, and at the right a button for the menu. Add
/// items with header_fits(), and end it with end_row().
void begin_header(Session& session, Panel panel, const char* title);
/// A button that switches between selecting and moving the view.
void mode_button(Session& session);
/// Moves on in the header if this much space is left before the menu's button.
[[nodiscard]] bool header_fits(float width);

} // namespace tracker::app
