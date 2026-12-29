#pragma once

#include "core/project.h"
#include "engine/midi_sender.h"
#include "modules/module.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace tracker::engine {

/// Turns the events that modules get into messages for MIDI devices. For the audio thread.
class ModuleMidi {
public:
    /// Controller numbers from here on mean those of MIDI, in patterns and for event modules.
    static constexpr std::uint8_t first_controller = 0x80;

    /// Messages that effect 35 can send in place of a controller.
    enum Replacement : std::uint8_t { program, pressure, pitch_bend, replacements };

    /// What belongs to one module of the song.
    struct Settings {
        Settings() = default;
        explicit Settings(const core::MidiOutput& output) noexcept;

        std::uint64_t port = 0; ///< 0 if it sends nothing.
        std::uint8_t channel = 0;
        std::int16_t bank = core::MidiOutput::none;
        std::int16_t program = core::MidiOutput::none;
        /// Bank and program are still to be sent, before anything else.
        bool program_due = true;
        /// For each Replacement, the controller whose place it takes, or 0.
        std::array<std::uint8_t, replacements> bindings{};

        [[nodiscard]] bool same_target(const Settings& other) const noexcept {
            return port == other.port && channel == other.channel;
        }
        /// What effect 35 does.
        void bind(std::uint8_t replacement, std::uint8_t controller) noexcept;
        /// As at the start of a song.
        void reset() noexcept;
        /// Goes on where another version of the same module was.
        void continue_from(const Settings& earlier) noexcept;
    };

    /// Null turns everything off.
    void set_sender(MidiSender* sender) noexcept { sender_ = sender; }
    [[nodiscard]] bool active(const Settings& settings) const noexcept {
        return sender_ != nullptr && settings.port != 0;
    }

    /// An event for the module of a slot. A muted one begins no notes. `offset` is a frame of the
    /// block.
    void handle(std::uint32_t slot, Settings& settings, const modules::Event& event,
                std::uint32_t offset, bool muted) noexcept;
    /// A controller from `first_controller` on, with an automation value. `short_values` leaves out
    /// the lower half of those that have 14 bits.
    void control(Settings& settings, std::uint8_t controller, std::int32_t value,
                 std::uint32_t offset, bool short_values) noexcept;
    /// Ends the notes of all modules for which `ends` is true. It gets a slot.
    template <typename Predicate> void end_notes(Predicate ends, std::uint32_t offset) noexcept {
        for (auto& note : notes_) {
            if (note.id != 0 && ends(note.slot)) {
                end(note, offset);
            }
        }
    }

private:
    /// All modules share these. If they run out, the oldest note ends.
    static constexpr std::size_t max_notes = 256;

    struct Note {
        modules::NoteId id = 0; ///< 0 if it doesn't sound.
        std::uint64_t age = 0;  ///< Older ones have lower numbers.
        std::uint64_t port = 0;
        std::uint32_t slot = 0;
        std::uint8_t channel = 0;
        std::uint8_t key = 0;
    };

    void begin(std::uint32_t slot, Settings& settings, const modules::Event& event,
               std::uint32_t offset) noexcept;
    void end(Note& note, std::uint32_t offset) noexcept;
    void send_program(Settings& settings, std::uint32_t offset) noexcept;

    MidiSender* sender_ = nullptr;
    std::array<Note, max_notes> notes_{};
    std::uint64_t last_age_ = 0;
};

} // namespace tracker::engine
