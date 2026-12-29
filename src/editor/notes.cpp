#include "editor/notes.h"

#include "core/edit.h"

#include <algorithm>
#include <array>
#include <format>
#include <string_view>

namespace tracker::editor {

namespace {
constexpr std::uint32_t top_velocity = 0x80;
}

std::string note_name(std::uint8_t note) {
    constexpr std::array<std::string_view, 12> names{"C-", "C#", "D-", "D#", "E-", "F-",
                                                     "F#", "G-", "G#", "A-", "A#", "B-"};
    if (note == 0) {
        return "---";
    }
    if (note <= core::highest_note) {
        return std::format("{}{}", names[(note - 1U) % 12U], (note - 1) / 12);
    }
    switch (note) {
    case core::NoteEvent::note_off:
        return "===";
    case core::NoteEvent::set_pitch:
        return "SP";
    case core::NoteEvent::previous_track:
        return "<<";
    case core::NoteEvent::stop_module:
        return "XX";
    default:
        return std::format("x{:02X}", note);
    }
}

std::string field_text(const core::NoteEvent& event, Field field, bool wide) {
    switch (field) {
    case Field::note:
        return note_name(event.note);
    case Field::velocity:
        return event.velocity == 0 ? "--" : std::format("{:02X}", event.velocity - 1);
    case Field::module:
        if (event.module == 0) {
            return wide ? "----" : "--";
        }
        return wide ? std::format("{:04X}", event.module - 1)
                    : std::format("{:02X}", event.module - 1);
    case Field::controller:
        return event.controller == 0 ? "--" : std::format("{:02X}", event.controller);
    case Field::effect:
        return event.effect == 0 ? "--" : std::format("{:02X}", event.effect);
    case Field::value:
        break;
    }
    const bool used = event.value != 0 || event.controller != 0 || event.effect != 0 ||
                      event.note == core::NoteEvent::set_pitch;
    return used ? std::format("{:04X}", event.value) : "----";
}

void type_digit(core::NoteEvent& event, Field field, std::uint32_t digit, bool wide) {
    const auto shift = [digit](std::uint32_t value, std::uint32_t mask) {
        return (value << 4U | digit) & mask;
    };
    switch (field) {
    case Field::note:
        break;
    case Field::velocity: {
        const auto value = shift(event.velocity == 0 ? 0U : event.velocity - 1U, 0xFF);
        event.velocity = static_cast<std::uint8_t>(std::min(value, top_velocity) + 1);
        break;
    }
    case Field::module: {
        const auto value = shift(event.module == 0 ? 0U : event.module - 1U, wide ? 0xFFFF : 0xFF);
        event.module = static_cast<std::uint16_t>(std::min(value, 0xFFFEU) + 1);
        break;
    }
    case Field::controller:
        event.controller = static_cast<std::uint8_t>(shift(event.controller, 0xFF));
        break;
    case Field::effect:
        event.effect = static_cast<std::uint8_t>(shift(event.effect, 0xFF));
        break;
    case Field::value:
        event.value = static_cast<std::uint16_t>(shift(event.value, 0xFFFF));
        break;
    }
}

void clear_field(core::NoteEvent& event, Field field) { core::set_field(event, field, 0); }

} // namespace tracker::editor
