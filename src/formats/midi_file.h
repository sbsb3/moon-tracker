#pragma once

#include "formats/import_result.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace tracker::formats {

/// A message for a channel. Times count ticks from the start of the file.
struct MidiEvent {
    static constexpr std::uint8_t note_off = 0x80;
    static constexpr std::uint8_t note_on = 0x90; ///< With velocity 0, it ends the note.
    static constexpr std::uint8_t control_change = 0xB0;
    static constexpr std::uint8_t program_change = 0xC0;
    static constexpr std::uint8_t channel_pressure = 0xD0;
    static constexpr std::uint8_t pitch_bend = 0xE0;

    std::uint64_t time = 0;
    std::uint8_t type = 0;    ///< One of the above, or 0xA0 for the pressure of a key.
    std::uint8_t channel = 0; ///< 0 to 15.
    std::uint8_t first = 0;   ///< Data bytes, 0 to 127.
    std::uint8_t second = 0;  ///< 0 if the message has only one.

    bool operator==(const MidiEvent&) const = default;
};

struct MidiTempo {
    std::uint64_t time = 0;
    std::uint32_t microseconds = 500'000; ///< Of a quarter note. Never 0.

    bool operator==(const MidiTempo&) const = default;
};

struct MidiTimeSignature {
    std::uint8_t beats = 4;      ///< In a bar. Never 0.
    std::uint8_t unit_power = 2; ///< A beat is a note of 1 / 2^unit_power.

    bool operator==(const MidiTimeSignature&) const = default;
};

struct MidiTrack {
    std::string name;              ///< As it is in the file, in an unknown encoding.
    std::vector<MidiEvent> events; ///< By time.

    bool operator==(const MidiTrack&) const = default;
};

/// What we use of a standard MIDI file. All tracks play together.
struct MidiFile {
    std::uint16_t ticks_per_quarter = 480;           ///< 1 to 32767.
    std::uint64_t length = 0;                        ///< Where the last track ends.
    std::vector<MidiTempo> tempos;                   ///< By time. 120 BPM before the first one.
    std::optional<MidiTimeSignature> time_signature; ///< The first one.
    std::vector<MidiTrack> tracks;

    bool operator==(const MidiFile&) const = default;
};

/// Limits on hostile files.
struct MidiLimits {
    static constexpr std::size_t events = std::size_t{1} << 22U; ///< With changes of tempo.
    static constexpr std::size_t tracks = 65535;
    /// The longest time between two events that a file can hold.
    static constexpr std::uint64_t delta = (std::uint64_t{1} << 28U) - 1;
};

[[nodiscard]] bool is_midi_file(std::span<const std::byte> file) noexcept;

/// Reads a standard MIDI file. A damaged track yields what comes before the damage. A file that
/// counts in frames of a film instead of notes gets a tempo at which a quarter lasts a second.
[[nodiscard]] ImportResult<MidiFile> read_midi(std::span<const std::byte> file);

/// Writes a file of format 1. The first track may have a name and events like the others, and gets
/// the tempo. No two events may be farther apart than MidiLimits::delta.
[[nodiscard]] std::vector<std::byte> write_midi(const MidiFile& file);

} // namespace tracker::formats
