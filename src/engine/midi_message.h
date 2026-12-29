#pragma once

#include <array>
#include <cstdint>

namespace tracker::engine {

/// A MIDI message of up to three bytes. Longer ones aren't used.
struct MidiMessage {
    std::array<std::uint8_t, 3> bytes{};
    std::uint8_t size = 0;
    /// When it arrived, or is to be sent, as by Player::now(). For input, only the clock needs it.
    std::int64_t time = 0;
};

} // namespace tracker::engine
