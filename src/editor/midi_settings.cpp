#include "editor/midi_settings.h"

#include <algorithm>

namespace tracker::editor {

namespace {

constexpr unsigned note_off = 0x80;
constexpr unsigned note_on = 0x90;
constexpr unsigned system = 0xF0;
/// Song position, clock, start, continue and stop.
constexpr std::array<unsigned, 5> sync_messages{0xF2, 0xF8, 0xFA, 0xFB, 0xFC};
constexpr std::int32_t highest = 0x7F;
constexpr std::int32_t semitones = 12;

} // namespace

bool MidiSettings::listens_to(std::string_view port) const noexcept {
    return every_device || (!port.empty() && port == sync_port) ||
           (!port.empty() &&
            std::ranges::any_of(devices, [&](const auto& device) { return device.port == port; }));
}

std::optional<engine::MidiMessage>
MidiSettings::filter(std::string_view port, engine::MidiMessage message) const noexcept {
    const unsigned status = message.bytes[0];
    if (message.size == 0 || status < note_off) {
        return std::nullopt;
    }
    if (status >= system) {
        const bool known = std::ranges::find(sync_messages, status) != sync_messages.end();
        return known && !port.empty() && port == sync_port ? std::optional(message) : std::nullopt;
    }
    const unsigned channel = (status & 0x0FU) + 1;
    const auto accepts = [&](std::uint8_t wanted) {
        return wanted == any_channel || wanted == channel;
    };
    if (!every_device && (port.empty() || std::ranges::none_of(devices, [&](const auto& device) {
                              return device.port == port && accepts(device.channel);
                          }))) {
        return std::nullopt;
    }
    const unsigned kind = status & 0xF0U;
    if (message.size != 3 || (kind != note_on && kind != note_off)) {
        return message;
    }
    const std::int32_t key = message.bytes[1] + octaves * semitones;
    if (message.bytes[1] > highest || key < 0 || key > highest) {
        return std::nullopt;
    }
    message.bytes[1] = static_cast<std::uint8_t>(key);
    if (ignore_velocity && kind == note_on && message.bytes[2] != 0) { // 0 ends a note.
        message.bytes[2] = highest;
    }
    return message;
}

void MidiSettings::set_octaves(std::int64_t value) noexcept {
    octaves = static_cast<std::int32_t>(std::clamp<std::int64_t>(value, -max_octaves, max_octaves));
}

void MidiSettings::set_channel(std::uint8_t& channel, std::int64_t value) noexcept {
    if (value >= any_channel && value <= channels) {
        channel = static_cast<std::uint8_t>(value);
    }
}

} // namespace tracker::editor
