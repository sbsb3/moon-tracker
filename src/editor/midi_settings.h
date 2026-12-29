#pragma once

#include "engine/midi_player.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace tracker::editor {

/// Which MIDI messages are used, and how they are changed before anything else sees them.
struct MidiSettings {
    static constexpr std::uint8_t any_channel = 0;
    static constexpr std::uint8_t channels = 16;
    static constexpr std::int32_t max_octaves = 5;

    struct Device {
        std::string port;                   ///< Empty for none.
        std::uint8_t channel = any_channel; ///< Counted from 1. Others are ignored.

        bool operator==(const Device&) const = default;
    };

    bool every_device = true; ///< Otherwise only those in the list.
    std::array<Device, 4> devices;
    std::uint8_t note_channel = any_channel; ///< Of the selected module; see midi_map().
    std::int32_t octaves = 0;                ///< Moves the notes up.
    bool ignore_velocity = false;            ///< Every note is played with full velocity.
    std::string
        sync_port; ///< Whose clock and transport are used, for notes or not. Empty for none.

    [[nodiscard]] bool listens_to(std::string_view port) const noexcept;
    /// The message to use for one from this port. Nothing if it is ignored. Doesn't allocate.
    [[nodiscard]] std::optional<engine::MidiMessage>
    filter(std::string_view port, engine::MidiMessage message) const noexcept;

    void set_octaves(std::int64_t value) noexcept;
    /// Without an effect if there is no such channel.
    static void set_channel(std::uint8_t& channel, std::int64_t value) noexcept;

    bool operator==(const MidiSettings&) const = default;
};

} // namespace tracker::editor
