#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace tracker::core {

using ChunkId = std::array<char, 4>;

/// Data from an imported file that the model doesn't interpret, kept so that saving loses nothing.
struct ForeignChunk {
    ChunkId id{};
    std::vector<std::byte> data;

    bool operator==(const ForeignChunk&) const = default;
};

/// A member of a project file that this version doesn't know, kept for the same reason.
struct ForeignMember {
    std::string name;
    std::string json; ///< The value as it was written.

    bool operator==(const ForeignMember&) const = default;
};

/// A file inside a project file that nothing refers to.
struct ForeignFile {
    std::string path;
    std::vector<std::byte> data;

    bool operator==(const ForeignFile&) const = default;
};

struct Color {
    std::uint8_t red = 0;
    std::uint8_t green = 0;
    std::uint8_t blue = 0;

    bool operator==(const Color&) const = default;
};

/// One cell of a pattern. Zero in any field means "nothing here".
struct NoteEvent {
    static constexpr std::uint8_t note_off = 128;
    static constexpr std::uint8_t all_notes_off = 129;
    static constexpr std::uint8_t stop_all = 130;
    static constexpr std::uint8_t set_pitch = 133;      ///< A note whose pitch is `value`.
    static constexpr std::uint8_t previous_track = 134; ///< The rest is for the track before.
    static constexpr std::uint8_t stop_module = 140;

    std::uint8_t note = 0;       ///< 1-based note; 128 and above are commands.
    std::uint8_t velocity = 0;   ///< Velocity plus one.
    std::uint16_t module = 0;    ///< Module slot plus one.
    std::uint8_t controller = 0; ///< Controller number, 1-based.
    std::uint8_t effect = 0;
    std::uint16_t value = 0; ///< Parameter of the controller or effect.

    bool operator==(const NoteEvent&) const = default;
};

struct Pattern {
    /// Bits of `appearance`.
    static constexpr std::uint32_t flag_no_icon = 1U << 0U;
    /// Notes sound on after the end of the pattern. Only with supertracks.
    static constexpr std::uint32_t flag_keep_notes = 1U << 1U;

    std::string name;
    std::uint32_t tracks = 0;
    std::uint32_t lines = 0;
    /// Line by line, `tracks` events each. A damaged file can leave this shorter than
    /// tracks * lines, so read it through event_at().
    std::vector<NoteEvent> events;

    std::uint32_t height = 0;                      ///< Height on the timeline.
    std::uint32_t appearance = 0;                  ///< Flags, as in the SunVox file.
    std::optional<std::array<std::byte, 32>> icon; ///< 16x16, one bit per pixel.
    Color foreground{0, 0, 0};
    Color background{255, 255, 255};

    /// Empty for positions outside the pattern or its stored events.
    [[nodiscard]] NoteEvent event_at(std::uint32_t track, std::uint32_t line) const noexcept;

    bool operator==(const Pattern&) const = default;
};

/// Plays the pattern of another slot at its own position.
struct PatternClone {
    std::int32_t source = 0;

    bool operator==(const PatternClone&) const = default;
};

/// Slots keep their numbers: clones refer to them, and empty ones count.
struct PatternSlot {
    static constexpr std::int32_t supertrack_height = 32;
    static constexpr std::int32_t max_supertracks = 64;

    /// Bits of `flags`.
    static constexpr std::uint32_t flag_clone = 1U << 0U;
    static constexpr std::uint32_t flag_mute = 1U << 3U;
    static constexpr std::uint32_t flag_solo = 1U << 4U; ///< Muted ones stay silent even so.

    std::variant<std::monostate, Pattern, PatternClone> content;
    std::int32_t x = 0; ///< Timeline position in lines.
    std::int32_t y = 0;
    std::uint32_t flags = 0; ///< As in the SunVox file.
    std::vector<ForeignChunk> foreign;
    std::vector<ForeignMember> foreign_members;

    /// The row of the timeline that is nearest to the slot. Can be negative.
    [[nodiscard]] std::int32_t row() const noexcept;
    /// The supertrack that it plays on. All rows beyond the first and the last belong to these.
    [[nodiscard]] std::int32_t supertrack() const noexcept;

    /// Whether the song plays it. `any_solo` is Project::has_solo_pattern().
    [[nodiscard]] bool heard(bool any_solo) const noexcept {
        return (flags & flag_mute) == 0 && (!any_solo || (flags & flag_solo) != 0);
    }

    [[nodiscard]] bool empty() const noexcept {
        return content.index() == 0 && foreign.empty() && foreign_members.empty();
    }

    bool operator==(const PatternSlot&) const = default;
};

/// A numbered block of module-specific data, such as a sample or a drawn waveform.
struct ModuleData {
    std::uint32_t index = 0;
    std::vector<std::byte> bytes;
    std::optional<std::uint32_t> flags;
    std::optional<std::uint32_t> sample_rate;

    bool operator==(const ModuleData&) const = default;
};

/// Lets a controller of a MIDI device change one of a module's controllers.
struct MidiControl {
    static constexpr std::uint8_t channels = 16;
    static constexpr std::uint8_t highest_number = 119; ///< Those above are commands.

    std::uint8_t controller = 0; ///< SunVox controller number, 1-based.
    std::uint8_t channel = 0;    ///< 1 to 16, or 0 for all.
    std::uint8_t number = 0;     ///< Of the MIDI controller.
    /// Values as in patterns, for the ends of its way. The first may be the larger one.
    std::uint16_t first = 0;
    std::uint16_t last = 0x8000;

    [[nodiscard]] constexpr bool valid() const noexcept {
        return controller != 0 && channel <= channels && number <= highest_number;
    }

    bool operator==(const MidiControl&) const = default;
};

/// What modules show of their sound in the module view.
enum class ModulePicture : std::uint8_t {
    none,
    oscilloscope,
    points,
    bars,
    mirrored_bars,
    stereo,
    spectrum
};

/// As in project files and settings, in the order of the values.
inline constexpr std::array<std::string_view, 7> module_picture_names{
    "none", "oscilloscope", "points", "bars", "mirrored_bars", "stereo", "spectrum"};

/// Which notes of MIDI devices a module plays.
struct MidiNotes {
    static constexpr std::uint8_t channels = 16;
    static constexpr std::uint8_t any_channel = 0;

    enum class When : std::uint8_t { selected, always, never };

    When when = When::selected;         ///< `selected`: while the user works on it.
    std::uint8_t channel = any_channel; ///< 1 to 16, or 0 for all.

    [[nodiscard]] constexpr bool valid() const noexcept {
        return when <= When::never && channel <= channels;
    }

    bool operator==(const MidiNotes&) const = default;
};

/// The MIDI device that plays what a module plays.
struct MidiOutput {
    static constexpr std::uint8_t channels = 16;
    static constexpr std::int16_t none = -1;
    static constexpr std::int16_t highest_bank = 16383;
    static constexpr std::int16_t highest_program = 127;

    std::string port;         ///< Its name, or empty for none.
    std::uint8_t channel = 1; ///< 1 to 16.
    /// Chosen before the first note, unless they are `none`.
    std::int16_t bank = none;
    std::int16_t program = none;

    [[nodiscard]] constexpr bool valid() const noexcept {
        return channel >= 1 && channel <= channels && bank >= none && bank <= highest_bank &&
               program >= none && program <= highest_program;
    }

    bool operator==(const MidiOutput&) const = default;
};

struct Module {
    static constexpr std::uint32_t flag_output = 1U << 1U;
    static constexpr std::uint32_t flag_mute = 1U << 7U;
    static constexpr std::uint32_t flag_solo = 1U << 8U;
    static constexpr std::uint32_t flag_bypass = 1U << 14U;

    static constexpr std::int32_t no_link = -1;

    std::string name;
    std::string type; ///< SunVox type name; empty for the output module.
    std::uint32_t flags = 0;
    std::int32_t finetune = 0;
    std::int32_t relative_note = 0;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t layer = 0;
    std::uint32_t scale = 256;
    std::optional<Color> color;
    std::optional<ModulePicture> picture; ///< Without one, that of the module view.
    /// Slots of the modules feeding this one. no_link entries are unused and keep their place.
    std::vector<std::int32_t> inputs;
    /// For each input, its place among the outputs of the module that it comes from. It matters for
    /// modules that send events; see links.h. Shorter than `inputs` if the rest are 0.
    std::vector<std::int32_t> input_ports;
    /// For each input, the SunVox number of the controller that the link leads to, or 0 if it leads
    /// to the whole module. Read it with link_target() in links.h. Shorter if the rest are 0.
    std::vector<std::int32_t> input_targets;
    std::vector<std::int32_t> controllers;  ///< In SunVox controller order.
    std::vector<MidiControl> midi_controls; ///< At most one for each controller.
    MidiNotes midi_notes;
    MidiOutput midi_output;
    std::uint32_t data_slots = 0; ///< Declared number of data blocks.
    std::vector<ModuleData> data;
    std::vector<ForeignChunk> foreign;
    std::vector<ForeignMember> foreign_members;

    bool operator==(const Module&) const = default;
};

struct Project {
    /// Patterns in the same row of the timeline share their tracks.
    static constexpr std::uint32_t flag_supertracks = 1U << 0U;

    std::string name;
    std::uint32_t version = 0;      ///< SunVox version that wrote the file.
    std::uint32_t base_version = 0; ///< Version the song was started in, or 0.
    std::uint32_t flags = 0;        ///< As in the SunVox file.
    std::int32_t bpm = 125;
    std::int32_t ticks_per_line = 6;
    /// Effects 40 to 5F round down to a tick, as in SunVox. Otherwise they are exact to a frame.
    bool whole_tick_delays = false;
    /// Where a song that repeats goes on after its last line. Beyond the song, it is the start.
    std::int32_t restart_line = 0;
    std::uint32_t global_volume = 80;
    /// The time grid of the pattern editor, which the metronome follows too.
    static constexpr std::uint32_t max_grid = 32;
    std::uint32_t grid_beat = 4; ///< In lines, from 1.
    std::uint32_t grid_bar = 4;  ///< In beats; 0 for no bars.

    /// What another device may do with the song by MIDI. The same bits, shifted by 3, concern
    /// programs that SunVox runs inside of; they are only kept.
    static constexpr std::uint32_t sync_transport = 1U << 0U; ///< Start and stop it.
    static constexpr std::uint32_t sync_tempo = 1U << 1U;
    static constexpr std::uint32_t sync_position = 1U << 2U;
    std::uint32_t sync = 9; ///< As in the SunVox file. Its default is start and stop.

    std::vector<PatternSlot> patterns;
    std::vector<std::optional<Module>> modules; ///< Slot 0 is the output.
    std::vector<ForeignChunk> foreign;
    std::vector<ForeignMember> foreign_members;
    std::vector<ForeignFile> foreign_files;

    /// The pattern that a slot plays, following a clone to its source. Null if there is none.
    [[nodiscard]] const Pattern* pattern_for_slot(std::size_t slot) const noexcept;

    [[nodiscard]] bool has_module(std::int64_t slot) const noexcept;

    /// Whether only the patterns with flag_solo play. Muted ones count too.
    [[nodiscard]] bool has_solo_pattern() const noexcept;

    [[nodiscard]] bool has_supertracks() const noexcept { return (flags & flag_supertracks) != 0; }

    bool operator==(const Project&) const = default;
};

} // namespace tracker::core
