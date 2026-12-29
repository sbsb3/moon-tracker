#pragma once

#include "app/module_look.h"
#include "app/pattern_look.h"
#include "app/platform.h"
#include "app/record_settings.h"
#include "app/theme.h"
#include "app/timeline_look.h"
#include "core/edit.h"
#include "editor/brush.h"
#include "editor/document.h"
#include "editor/notes.h"
#include "editor/song_stack.h"
#include "editor/time_grid.h"
#include "engine/player.h"

#include <imgui.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace tracker::app {

/// Works out which part of the interface has the keyboard.
enum class Panel : std::uint8_t { none, pattern, timeline, modules, controllers, keyboard };
inline constexpr std::size_t panel_count = 6;

/// The windows of the pattern's tools; see PatternTools.
enum class ToolWindow : std::uint8_t {
    none,
    transition,
    transpose,
    shift,
    replace,
    effect,
    draw,
    count
};

/// What dragging in the pattern does instead of selecting, while writing is on.
enum class DrawTool : std::uint8_t {
    none,
    brush,
    note_off,
    velocity_levels,
    value_levels,
    erase_column,
    erase_cells,
    pick, ///< Plays cells and copies them to the brush.
    count
};

/// A note that the user holds, on a keyboard or with the mouse.
struct HeldNote {
    std::uint8_t note = 0; ///< As in patterns.
    std::uint32_t module = 0;
    modules::NoteId id = 0;
};

/// A rectangle of the window.
struct Area {
    ImVec2 position;
    ImVec2 size;
};

/// Several slots that are selected, one of which is the current one: controllers and notes belong
/// to it alone.
class SlotSelection {
public:
    [[nodiscard]] const std::vector<std::size_t>& slots() const noexcept { return slots_; }
    [[nodiscard]] bool contains(std::size_t slot) const;
    /// Selects these, and returns which one becomes the current one: `wanted` if it is among them.
    std::size_t set(std::vector<std::size_t> slots, std::size_t wanted);
    /// Adds a slot, which becomes the current one, or removes it. The last one stays.
    std::size_t toggle(std::size_t slot, std::size_t current);

private:
    std::vector<std::size_t> slots_; ///< Sorted, without duplicates.
};

/// Everything that the views share: the song, its player, and what is selected.
///
/// The song is the one that is shown, which can be inside a MetaModule. The document always has the
/// outermost one, which is what is saved and exported.
class Session {
public:
    struct Cursor {
        std::uint32_t track = 0;
        std::uint32_t line = 0;
        editor::Field field = editor::Field::note;
    };

    Session(Platform& platform, SoundSettings sound);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    [[nodiscard]] editor::Document& document() noexcept { return document_; }
    [[nodiscard]] const core::Project& project() const noexcept { return *current(); }
    [[nodiscard]] engine::Player& player() noexcept { return *player_; }
    [[nodiscard]] const engine::Player::Status& status() const noexcept { return status_; }
    [[nodiscard]] const engine::Player::Load& load() const noexcept { return load_; }
    /// Of the output. It rises at once and falls slowly.
    [[nodiscard]] const engine::Player::Peaks& level() const noexcept { return level_; }
    /// Of a module, in the same way. 0 unless the modules are watched.
    [[nodiscard]] float module_level(std::size_t slot) const noexcept {
        return slot < module_levels_.size() ? module_levels_[slot] : 0.0F;
    }
    [[nodiscard]] const std::string& sound_status() const noexcept { return sound_status_; }
    /// Whether the settings let Input modules hear something.
    [[nodiscard]] bool may_listen() const noexcept { return sound_.listen; }
    [[nodiscard]] std::uint32_t sample_rate() const noexcept { return sound_.sample_rate; }

    /// Call it once per frame.
    void update();

    /// Changes the song. `change` gets the project; if it returns false, nothing happens. See
    /// core::History::commit() for `merge`. References to the earlier version stay valid until the
    /// next update().
    template <typename Change>
    bool edit(std::string name, Change change, std::string_view merge = {}) {
        auto next = project();
        if constexpr (std::is_void_v<decltype(change(next))>) {
            change(next);
        } else if (!change(next)) {
            return false;
        }
        keep_version();
        if (!commit(std::move(next), std::move(name), merge)) {
            return false;
        }
        changed();
        return true;
    }
    void undo();
    void redo();
    /// After another song was opened: starts a new player for it.
    void song_replaced();
    /// Shows the song inside a MetaModule from the next frame on, or says why that isn't possible.
    /// The player then plays only that song.
    void open_inside(std::size_t slot) { open_request_ = slot; }
    /// Goes back to the song around this one, also from the next frame on.
    void close_inside() { close_request_ = true; }
    /// How many songs are around this one.
    [[nodiscard]] std::size_t depth() const noexcept { return inside_.depth(); }
    /// The names of the modules that this song is in, from the outside. Empty for the outermost.
    [[nodiscard]] std::string place() const;
    /// Uses other devices. Another sample rate needs a new player, so the song stops then.
    void set_sound(const SoundSettings& settings);

    void play(std::int64_t line);
    /// Repeats the selected pattern. Another one that is selected meanwhile follows at its end.
    void play_pattern();
    /// Moves the cursor of the timeline. If the song plays, it goes on there.
    void seek(std::int64_t line);
    void stop();

    /// Starts to record what is played, or ends it. The song goes on, or starts at the cursor of
    /// the timeline.
    void toggle_recording();
    /// Puts what was recorded into a new pattern, in one step.
    void finish_recording();
    [[nodiscard]] bool recording() const noexcept { return recording_.has_value(); }
    /// Reports a change of the selected module that was made here, in case it is recorded. The song
    /// has it already.
    void record_change(const modules::ControllerInfo& info, std::int32_t value);
    /// What a module records at the moment, which isn't in the song yet.
    struct SoundTake {
        std::uint32_t number = 0;
        std::size_t module = 0; ///< Slot.
        modules::SoundFormat format;
        std::vector<float> values;

        [[nodiscard]] double seconds() const {
            return static_cast<double>(values.size()) / format.channels / format.sample_rate;
        }
    };
    /// Null if the module doesn't record.
    [[nodiscard]] const SoundTake* sound_take(std::size_t slot) const noexcept;
    /// Lets the selected Sampler record the sound that it gets, or ends that. Then the sound comes
    /// into the song, in one step.
    void toggle_sound_recording();

    /// Everything that isn't in the song yet, before the song is saved, replaced or undone.
    void settle() {
        finish_recording();
        finish_sound_takes();
        store_midi();
    }

    void press(std::uint8_t note);
    void release(std::uint8_t note);
    [[nodiscard]] const std::vector<HeldNote>& held() const noexcept { return held_; }
    /// Whether a note sounds that was played here.
    [[nodiscard]] bool sounds(std::uint8_t note) const noexcept;

    /// Plays the notes of these cells until the keys or the mouse button that asked for it are
    /// released.
    void audition(std::span<const core::NoteEvent> cells);
    /// Whether the keys that asked for it are still held, so that they don't play it again.
    [[nodiscard]] bool auditioning() const;
    /// Copies cells of the pattern to the brush, and plays the first line of them if asked. False
    /// if nothing is there.
    bool copy_to_brush(const core::Block& block, core::Columns columns, bool play);
    /// Plays the first line of the brush.
    void play_brush();

    /// A note at any pitch, which can move while it sounds. There is only one. The pitch is in
    /// 1/256 semitones above C0, and the velocity from 0 to 256.
    void touch(std::int32_t pitch, std::int32_t velocity);
    void end_touch();
    [[nodiscard]] bool touching() const noexcept { return touch_.has_value(); }

    /// Writes a note or a command at the cursor and moves on, or where the song plays if it's
    /// followed. Only if `writing` is set, and not while notes are recorded. `velocity` is that of
    /// patterns. Without `player`, the selected module plays it.
    void write_note(std::uint8_t note, std::uint8_t velocity = 0,
                    std::optional<std::size_t> player = {});
    /// The same with a pitch between the keys, as "set pitch" has it: lower values are higher. The
    /// velocity is that of patterns, and always written. Not into a cell that uses the value for
    /// something else.
    void write_pitch(std::uint16_t pitch, std::uint8_t velocity);
    void move_cursor(std::int64_t lines);
    /// Where notes and controllers are written: at the cursor, or where the song plays if it's
    /// followed.
    [[nodiscard]] std::uint32_t write_line() const;

    /// The pattern that the cursor is in; null if there is none.
    [[nodiscard]] const core::Pattern* pattern() const;
    /// The playing line within that pattern.
    [[nodiscard]] std::optional<std::uint32_t> playing_line() const;
    /// The line of the song that the cursor is on.
    [[nodiscard]] std::int64_t cursor_song_line() const;
    /// The selected block, or the cell under the cursor.
    [[nodiscard]] core::Block block() const;
    /// The columns of the block that tools change: all, unless some of a selection are chosen.
    [[nodiscard]] core::Columns columns() const {
        return selection ? selected_columns : core::Columns::all();
    }
    [[nodiscard]] const core::Module* selected_module() const;
    /// Selects a module and no other.
    void select_module(std::size_t slot);
    void select_pattern(std::size_t slot);
    /// Selects several. The current one stays if it is among them, or unless `current` is.
    void select_modules(std::vector<std::size_t> slots, std::optional<std::size_t> current = {});
    void select_patterns(std::vector<std::size_t> slots, std::optional<std::size_t> current = {});
    void toggle_module(std::size_t slot);
    void toggle_pattern(std::size_t slot);
    /// They exist, and the current one is among them. Empty if there is none.
    [[nodiscard]] const SlotSelection& modules() const noexcept { return modules_; }
    [[nodiscard]] const SlotSelection& patterns() const noexcept { return patterns_; }

    /// A value that a MIDI controller has set but that isn't in the song yet, as in patterns. The
    /// player has it already.
    [[nodiscard]] std::optional<std::uint16_t> midi_value(std::size_t slot,
                                                          std::uint8_t controller) const;
    /// Puts these values into the song, in one step. It happens by itself soon after the last
    /// movement: an edit for each would be slow, and set the sound back for a moment.
    void store_midi();

    /// See Platform::key_at().
    [[nodiscard]] ImGuiKey key_at(ImGuiKey key) const { return platform_.key_at(key); }
    /// Opens the menu of a panel where the mouse is.
    void open_menu_here(Panel panel) {
        menu_request = panel;
        menu_position = ImGui::GetIO().MousePos;
    }
    /// Module numbers need four digits.
    [[nodiscard]] bool wide_modules() const noexcept { return project().modules.size() > 256; }

    std::uint32_t songs = 0;      ///< Opened so far, so that views notice another one.
    std::size_t module = 0;       ///< Selected slot; see selected_module().
    std::size_t pattern_slot = 0; ///< See pattern().
    Cursor cursor;
    std::int32_t timeline_cursor = 0; ///< A line of the song.
    std::optional<core::Block> selection;
    /// Of the selection. A new one begins with all.
    core::Columns selected_columns = core::Columns::all();
    core::Clip clipboard; ///< Every panel has its own.
    editor::Brush brush;
    core::Columns brush_columns = core::Columns::all(); ///< That drawing with it changes.
    core::ModuleClip module_clipboard;
    core::PatternClip pattern_clipboard;
    bool writing = true;
    bool follow = true;
    std::int32_t octave = 4;       ///< Of the lower row of keys.
    std::int32_t step = 1;         ///< Lines to move after a note.
    bool navigating = false;       ///< The left mouse button moves the views instead of selecting.
    std::string message;           ///< For the status bar.
    std::uint32_t random_seed = 0; ///< Raise it after each use.
    bool popup_open = false;       ///< At the start of the frame; its keys aren't for the panels.
    Panel focused = Panel::none;
    Panel focus_request = Panel::pattern;
    /// A key that a panel used up in this frame, so that it isn't a shortcut.
    ImGuiKey used_key = ImGuiKey_None;
    bool show_pattern_properties = false;
    bool show_module_properties = false;
    std::vector<std::string> midi_outputs; ///< Ports that modules can play, as of the last search.
    void find_midi_outputs();
    bool show_theremin = false;
    bool show_midi = false; ///< Asks for the window that assigns MIDI controllers.
    struct HeardControl {
        std::uint8_t channel = 0; ///< 1 to 16.
        std::uint8_t number = 0;
    };
    std::optional<HeardControl> heard_control; ///< The MIDI controller that moved last.
    ToolWindow tool_window = ToolWindow::none; ///< The one to open.
    DrawTool draw_tool = DrawTool::none;
    PatternLook look; ///< App stores these four with the settings.
    ModuleLook module_look;
    TimelineLook timeline_look;
    RecordSettings record;
    bool watch_modules = false;               ///< Set it in every frame that shows their sound.
    bool linking = false;                     ///< Dragging from a module to another connects them.
    std::optional<ImVec2> menu_position;      ///< For `menu_request`, if not below its button.
    std::optional<Panel> menu_request;        ///< Whose menu should open; `none` for the main menu.
    std::array<Area, panel_count> contents{}; ///< Below the panels' headers, in this frame.
    Theme theme;

private:
    void changed();
    /// The song that is shown.
    [[nodiscard]] const std::shared_ptr<const core::Project>& current() const noexcept {
        return inside_.empty() ? document_.history().project() : inside_.song();
    }
    void keep_version() { earlier_.push_back(current()); }
    /// Makes this the current version, in the one history that all songs share.
    bool commit(core::Project next, std::string name, std::string_view merge);
    /// Where the user is in a song.
    struct View {
        std::size_t module = 0;
        std::size_t pattern_slot = 0;
        Cursor cursor;
        std::int32_t timeline_cursor = 0;
    };
    [[nodiscard]] View first_view() const;
    /// After another song has become the current one: starts a new player for it.
    void show_song(const View& view);
    void follow_requests();
    /// After undo() or redo() of this step.
    void history_moved(const std::string& name);
    /// Keeps the selection and the cursor inside the song.
    void fix_selection();
    void set_module(std::size_t slot);
    void set_pattern(std::size_t slot);
    void start_player();
    void start_sound();
    /// Tells the platform which MIDI devices the song plays.
    void choose_devices();
    /// A microphone is only used if the user wants it and the song has a module for it.
    [[nodiscard]] bool wants_to_listen() const;
    void send_midi_map();
    void read_midi();
    /// Which module a note on this channel is written for: the selected one, or else the first that
    /// plays it. Nothing if none does.
    [[nodiscard]] std::optional<std::size_t> midi_module(std::size_t channel) const;
    void read_performance();
    void read_sound_takes();
    void store_sound_take(SoundTake take);
    /// Ends all of them.
    void finish_sound_takes();
    void end_audition();
    /// After the player has cut all notes.
    void forget_notes();
    /// Whether notes are written now.
    [[nodiscard]] bool can_write() const;
    /// Changes a cell where notes are written, and moves on. `change` can refuse it.
    template <typename Change> bool write_cell(Change change);
    void update_metronome();
    void read_midi_control(const engine::MidiMessage& received);
    /// Another device has started or stopped the song, which the player has done already.
    void read_midi_transport(std::uint8_t status);

    Platform& platform_;
    SoundSettings sound_;
    bool listening_ = false; ///< The platform was asked for sound from outside.
    editor::Document document_;
    editor::SongStack inside_;
    std::vector<View> outer_views_; ///< Of the songs around this one.
    std::optional<std::size_t> open_request_;
    bool close_request_ = false;
    MidiQueue midi_;
    std::unique_ptr<engine::Player> player_;
    engine::Player::Status status_;
    engine::Player::Load load_;
    engine::Player::Peaks level_;
    std::vector<float> module_levels_; ///< By slot. Empty while nobody watches.
    std::string sound_status_;
    std::vector<HeldNote> held_;
    std::vector<HeldNote> auditioned_;
    std::vector<ImGuiKey> audition_keys_; ///< That asked for it, also buttons of the mouse.
    double audition_end_ = 0.0;           ///< It lasts until then at least.
    std::optional<HeldNote> touch_;
    SlotSelection modules_;
    SlotSelection patterns_;
    std::vector<std::shared_ptr<const core::Project>> earlier_; ///< Replaced in this frame.
    double next_load_ = 0.0;
    bool repeats_ = false;         ///< What the player has.
    std::size_t next_pattern_ = 0; ///< The one that the player was told to repeat.
    struct MidiValue {
        std::size_t module = 0;
        std::uint8_t controller = 0;
        std::uint16_t value = 0;
    };
    std::vector<std::string> played_ports_; ///< See choose_devices().
    engine::MidiMap midi_map_;              ///< What the player has.
    std::vector<MidiValue> midi_values_;    ///< See midi_value().
    double midi_time_ = 0.0;                ///< Of the last change.
    struct Recording {
        std::vector<engine::Performed> events;
        std::int64_t end = 0; ///< The line where the song has been last, plus one.
        std::size_t lost = 0;
    };
    std::optional<Recording> recording_;
    std::vector<SoundTake> sound_takes_;
    std::uint32_t take_ = 0;     ///< The number of the latest recording.
    editor::TimeGrid metronome_; ///< What the player has. A beat of 0 is none.
};

} // namespace tracker::app
