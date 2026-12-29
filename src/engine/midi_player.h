#pragma once

#include "engine/engine.h"
#include "engine/midi_message.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace tracker::engine {

/// What MIDI input does.
struct MidiMap {
    static constexpr std::size_t channels = 16;
    static constexpr std::uint32_t no_module = 0; ///< The output's slot, which plays no notes.
    /// How many modules can play the notes of one channel.
    static constexpr std::size_t max_layers = 8;
    static constexpr std::uint8_t any_channel = 0xFF;
    /// Every controller message is compared with all of the list, so it has a limit.
    static constexpr std::size_t max_controllers = 1024;

    struct Controller {
        std::uint8_t channel = any_channel;
        std::uint8_t number = 0; ///< MIDI controller.
        std::uint32_t module = 0;
        std::uint8_t controller = 0; ///< SunVox controller number, 1-based.
        /// Automation values for 0 and 127. The first may be the larger one.
        std::uint16_t first = 0;
        std::uint16_t last = modules::automation_max;

        /// The automation value for a controller message, if this one is meant.
        [[nodiscard]] constexpr std::optional<std::uint16_t>
        value_for(std::size_t from_channel, std::uint8_t from_number,
                  std::uint8_t value) const noexcept {
            if (from_number != number || (channel != any_channel && channel != from_channel)) {
                return std::nullopt;
            }
            constexpr std::int32_t highest = 127;
            const std::int32_t range = std::int32_t{last} - first;
            return static_cast<std::uint16_t>(first + range * value / highest);
        }
    };

    /// Slots of the modules that play the notes of a channel. Those that aren't used are
    /// `no_module`, and come last.
    using Layers = std::array<std::uint32_t, max_layers>;
    std::array<Layers, channels> note_modules{};
    std::vector<Controller> controllers;

    /// What another device may do with the song; see MidiSync.
    struct Sync {
        bool transport = false; ///< Start and stop it.
        bool tempo = false;
        bool position = false;
    };
    Sync sync;

    /// Lets a module play a channel, counted from 0. False if there is no more room.
    bool add_notes(std::size_t channel, std::uint32_t module) noexcept;
    /// The same for every channel.
    void add_notes(std::uint32_t module) noexcept;
};

/// Turns MIDI messages into notes and controller changes. For the audio thread.
///
/// Keys have the numbers of the notes in patterns, counted from 0: middle C, 60, is C5 there.
/// Modules differ in the octave that they play for a note, so no mapping suits them all.
class MidiPlayer {
public:
    /// The map must outlive its use here. Null ignores notes and mapped controllers.
    void set_map(const MidiMap* map) noexcept { map_ = map; }
    /// Damaged messages are ignored.
    void handle(const MidiMessage& message, Engine& engine) noexcept;
    /// Forgets the held notes, after the engine has cut them.
    void forget() noexcept;

private:
    /// All notes share these. If they run out, the oldest one ends.
    static constexpr std::size_t max_notes = 256;

    struct Note {
        modules::NoteId id = 0; ///< 0 if it doesn't sound.
        std::uint32_t module = 0;
        std::uint8_t channel = 0;
        std::uint8_t key = 0;
        bool pressed = false; ///< Otherwise only the pedal holds it.
    };

    struct Channel {
        std::int32_t bend = 0; ///< In 1/256 semitones.
        bool pedal = false;
    };

    void note_on(std::size_t channel, std::uint8_t key, std::uint8_t velocity,
                 Engine& engine) noexcept;
    void control(std::size_t channel, std::uint8_t number, std::uint8_t value,
                 Engine& engine) noexcept;
    static void release(Note& note, Engine& engine) noexcept;
    /// Those of a channel that the pedal alone holds, or all.
    void release_all(std::size_t channel, bool pressed_too, Engine& engine) noexcept;

    const MidiMap* map_ = nullptr;
    std::array<Channel, MidiMap::channels> channels_{};
    std::array<Note, max_notes> notes_{};
    modules::NoteId last_note_ = 0;
};

} // namespace tracker::engine
