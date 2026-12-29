#pragma once

#include "engine/midi_message.h"
#include "engine/spsc_queue.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string_view>

namespace tracker::engine {

/// Stands for the name of a MIDI port, so that the audio thread handles no text. 0 is no port, and
/// belongs to the empty name.
[[nodiscard]] std::uint64_t midi_port_id(std::string_view name) noexcept;

/// A message for a device.
struct OutgoingMidi {
    std::uint64_t port = 0; ///< See midi_port_id().
    MidiMessage message{};
};

/// Carries MIDI messages from the audio thread to the one that sends them.
class MidiSender {
public:
    // For the audio thread.

    /// Begins a block of sound that is made at this time. Blocks often come in bursts, so the time
    /// of the messages is evened out over several of them.
    void begin_block(std::int64_t time, std::uint32_t frames, std::uint32_t sample_rate) noexcept;
    /// `offset` is a frame of the block. False if there is no room. Messages that end notes still
    /// have some when others don't.
    bool add(std::uint64_t port, std::initializer_list<std::uint8_t> bytes, std::uint32_t offset,
             bool ends_note = false) noexcept;

    // For the other thread.

    [[nodiscard]] bool pop(OutgoingMidi& message) noexcept { return queue_.pop(message); }

private:
    static constexpr std::size_t capacity = 4096;

    SpscQueue<OutgoingMidi, capacity> queue_;
    std::int64_t block_time_ = 0;
    std::int64_t next_block_time_ = 0; ///< If the sound goes on without a gap.
    std::uint32_t sample_rate_ = 44100;
};

} // namespace tracker::engine
