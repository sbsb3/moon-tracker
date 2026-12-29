#pragma once

#include <imgui.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace tracker::app {

enum class Action : std::uint8_t {
    new_song,
    open_song,
    save_song,
    save_song_as,
    save_backup,
    merge_song,
    export_song,
    export_midi,
    song_properties,
    quit,
    close_song_inside,
    undo,
    redo,
    play_song,
    play_from_cursor,
    play_pattern,
    stop,
    go_to_start,
    toggle_repeat,
    record,
    pattern_to_timeline,
    timeline_to_pattern,
    focus_pattern,
    focus_timeline,
    focus_modules,
    focus_controllers,
    octave_up,
    octave_down,
    octave_0,
    octave_1,
    octave_2,
    octave_3,
    octave_4,
    octave_5,
    octave_6,
    octave_7,
    octave_8,
    larger,
    smaller,
    show_keyboard,
    larger_keyboard,
    smaller_keyboard,
    theremin,
    floating_toolbar,
    help,
    open_menu,
    open_panel_menu,
    layout_all,
    layout_timeline,
    layout_pattern,
    layout_modules_and_controllers,
    layout_controllers,
    layout_modules,
    next_layout,
    previous_layout,
    toggle_play,
    toggle_edit,
    toggle_follow,
    toggle_navigation,
    module_left,
    module_right,
    module_up,
    module_down,
    next_module,
    previous_module,
    next_synth,
    previous_synth,
    cut,
    copy,
    paste,
    select_all,
    select_begin,
    select_end,
    select_track,
    select_column,
    duplicate_block,
    paste_and_mix,
    note_off,
    set_pitch,
    previous_track,
    stop_module,
    insert_line,
    delete_line,
    transpose_up,
    transpose_down,
    transpose_octave_up,
    transpose_octave_down,
    transpose,
    interpolate,
    interpolate_velocity,
    interpolator,
    shift_up,
    shift_down,
    shift_lines,
    place_evenly,
    reverse_block,
    replace_values,
    set_effect,
    draw_tools,
    play_note,
    play_note_next,
    play_line,
    play_line_next,
    play_brush,
    copy_to_brush,
    paste_brush,
    clear_pattern,
    shrink_pattern,
    expand_pattern,
    slice_pattern,
    step_up,
    step_down,
    toggle_controls,
    toggle_hexadecimal,
    larger_pattern,
    smaller_pattern,
    pattern_properties,
    add_pattern,
    clone_pattern,
    duplicate_pattern,
    detach_pattern,
    delete_pattern,
    toggle_supertracks,
    toggle_keep_notes,
    slice_timeline,
    mute_pattern,
    solo_pattern,
    unmute_patterns,
    set_restart,
    toggle_snap,
    toggle_vertical,
    add_module,
    duplicate_module,
    detach_module,
    delete_module,
    connect_module,
    connect_controller,
    mute_module,
    solo_module,
    bypass_module,
    unmute_modules,
    randomize_module,
    write_controllers,
    find_module,
    make_metamodule,
    open_song_inside,
    toggle_linking,
    larger_module,
    smaller_module,
    module_properties,
    load_module,
    save_module,
    count
};
inline constexpr std::size_t action_count = static_cast<std::size_t>(Action::count);

/// Where a shortcut works.
enum class Context : std::uint8_t {
    everywhere,
    selection, ///< On what is selected in the timeline or the modules, or else in the pattern.
    pattern,   ///< Also from other panels, if they don't use the keys themselves.
    timeline,
    modules,
};

/// Up to two for one action. Unused ones are 0.
using Chords = std::array<ImGuiKeyChord, 2>;

/// The shortcuts to start from.
enum class KeyPreset : std::uint8_t {
    sunvox,
    alternative, ///< Function keys for the panels, and single keys for the modules.
};

struct ActionInfo {
    Action action = Action::count;
    std::string_view id; ///< In the settings file. Permanent once released.
    const char* label = "";
    Context context = Context::everywhere;
    Chords sunvox{};
    Chords alternative{};

    [[nodiscard]] const Chords& chords(KeyPreset preset) const noexcept {
        return preset == KeyPreset::sunvox ? sunvox : alternative;
    }
};

[[nodiscard]] const ActionInfo& info(Action action);

/// "Ctrl+Shift+S". Empty for no chord.
[[nodiscard]] std::string chord_text(ImGuiKeyChord chord);
/// The reverse. With `any_case`, "ctrl+shift+s" is understood too.
[[nodiscard]] std::optional<ImGuiKeyChord> parse_chord(std::string_view text,
                                                       bool any_case = false);
/// Whether the chord was pressed in this frame, with exactly its modifiers. Held keys repeat.
[[nodiscard]] bool chord_pressed(ImGuiKeyChord chord);
/// A chord that was pressed in this frame, except for modifiers on their own; 0 if there is none.
[[nodiscard]] ImGuiKeyChord any_chord_pressed();

/// The chords for every action.
///
/// Letters are those of the user's keyboard. Other signs are named after the keys of a US keyboard.
class Shortcuts {
public:
    explicit Shortcuts(KeyPreset preset = KeyPreset::sunvox) { reset(preset); }

    [[nodiscard]] const Chords& operator[](Action action) const {
        return chords_[static_cast<std::size_t>(action)];
    }
    [[nodiscard]] KeyPreset preset() const noexcept { return preset_; }
    /// Takes the chord away from whatever would answer to it in the same place.
    void set(Action action, std::size_t place, ImGuiKeyChord chord);
    void reset(KeyPreset preset);
    /// What the chord does in a panel with this context: `everywhere` if it has none of its own.
    /// `Action::count` for nothing.
    [[nodiscard]] Action find(ImGuiKeyChord chord, Context own) const;
    /// The first chord, for menus and tooltips.
    [[nodiscard]] std::string text(Action action) const;

private:
    KeyPreset preset_ = KeyPreset::sunvox;
    std::array<Chords, action_count> chords_{};
};

} // namespace tracker::app
