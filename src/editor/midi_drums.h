#pragma once

#include <array>
#include <cstdint>
#include <string_view>

/// The drums of General MIDI and those of the DrumSynth, for reading and writing MIDI files.
namespace tracker::editor {

inline constexpr std::string_view drum_type = "DrumSynth";
inline constexpr std::uint8_t drum_channel = 9; ///< Counted from 0. People call it 10.
inline constexpr std::uint8_t drum_kit = 4;     ///< The octave that MIDI files play, from 0.

/// For each drum of a kit, the key of General MIDI that is closest to it.
inline constexpr std::array<std::uint8_t, 12> general_midi_drums{
    36, 41, 45, 50,     // Bass drums; the higher ones stand for toms.
    44, 46, 42,         // Hi-hats: pedal, open, closed.
    38, 39, 40, 37, 75, // Snare drum, clap, electric snare, side stick, claves.
};

/// The drum of a kit that plays a key of General MIDI, from 0 to 11.
[[nodiscard]] constexpr std::uint8_t drum_for_key(std::uint8_t key) noexcept {
    for (std::uint8_t drum = 0; drum < general_midi_drums.size(); ++drum) {
        if (general_midi_drums[drum] == key) {
            return drum;
        }
    }
    switch (key) {
    case 35: // Acoustic bass drum.
        return 0;
    case 43: // High floor tom.
        return 1;
    case 47: // Low-mid tom.
        return 2;
    case 48: // Hi-mid tom.
        return 3;
    case 49: // Cymbals.
    case 51:
    case 52:
    case 53:
    case 55:
    case 57:
    case 59:
        return 5;
    case 54: // Tambourine, cabasa, maracas, triangles.
    case 69:
    case 70:
    case 80:
    case 81:
        return 6;
    default:
        return 11;
    }
}

} // namespace tracker::editor
