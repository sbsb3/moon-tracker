// Written from the description in the SunVox manual. docs/midi-output.md lists the guesses.

#include "engine/module_midi.h"

#include <algorithm>

namespace tracker::engine {

namespace {

enum Status : std::uint8_t {
    note_off = 0x80,
    note_on = 0x90,
    control_change = 0xB0,
    program_change = 0xC0,
    channel_pressure = 0xD0,
    pitch_bend_change = 0xE0,
};

constexpr std::uint8_t bank_select = 0;
/// The lower half of a controller below this one has the number that is higher by as much.
constexpr std::uint8_t long_controllers = 32;
constexpr std::int32_t data_max = 127;
constexpr std::int32_t long_max = 16383;

constexpr std::uint8_t status(Status kind, std::uint8_t channel) noexcept {
    return static_cast<std::uint8_t>(kind | channel);
}
/// The halves of a value with 14 bits.
constexpr std::uint8_t high(std::int32_t value) noexcept {
    return static_cast<std::uint8_t>(value >> 7);
}
constexpr std::uint8_t low(std::int32_t value) noexcept {
    return static_cast<std::uint8_t>(value & data_max);
}

} // namespace

ModuleMidi::Settings::Settings(const core::MidiOutput& output) noexcept {
    if (output.valid()) {
        port = midi_port_id(output.port);
        channel = static_cast<std::uint8_t>(output.channel - 1);
        bank = output.bank;
        program = output.program;
    }
}

void ModuleMidi::Settings::bind(std::uint8_t replacement, std::uint8_t controller) noexcept {
    if (replacement < bindings.size()) {
        bindings.at(replacement) = controller >= first_controller ? controller : 0;
    }
}

void ModuleMidi::Settings::reset() noexcept {
    program_due = true;
    bindings = {};
}

void ModuleMidi::Settings::continue_from(const Settings& earlier) noexcept {
    bindings = earlier.bindings;
    program_due = earlier.program_due || !same_target(earlier) || bank != earlier.bank ||
                  program != earlier.program;
}

void ModuleMidi::handle(std::uint32_t slot, Settings& settings, const modules::Event& event,
                        std::uint32_t offset, bool muted) noexcept {
    using modules::EventType;
    if (!active(settings)) {
        return;
    }
    switch (event.type) {
    case EventType::note_on:
        if (!muted) {
            begin(slot, settings, event, offset);
        }
        break;
    case EventType::note_off:
        for (auto& note : notes_) {
            if (note.id != 0 && note.id == event.note && note.slot == slot) {
                end(note, offset);
            }
        }
        break;
    case EventType::all_notes_off:
    case EventType::stop:
        end_notes([slot](std::uint32_t other) { return other == slot; }, offset);
        break;
    default: // The rest has no counterpart, or only one for the whole channel.
        break;
    }
}

void ModuleMidi::begin(std::uint32_t slot, Settings& settings, const modules::Event& event,
                       std::uint32_t offset) noexcept {
    if (event.velocity <= 0 || event.note == 0) {
        return; // A velocity of 0 would end a note.
    }
    const auto key = static_cast<std::uint8_t>(std::clamp(event.key, 0, data_max));
    // A device can't tell two notes with the same key apart, so the first one ends.
    for (auto& note : notes_) {
        if (note.id != 0 && note.port == settings.port && note.channel == settings.channel &&
            note.key == key) {
            end(note, offset);
        }
    }
    auto& note = *std::ranges::min_element(notes_, {}, &Note::age); // Free ones have 0.
    end(note, offset);
    send_program(settings, offset);
    const auto velocity = static_cast<std::uint8_t>(
        std::clamp(event.velocity * data_max / modules::max_velocity, 1, data_max));
    if (sender_->add(settings.port, {status(note_on, settings.channel), key, velocity}, offset)) {
        note = {event.note, ++last_age_, settings.port, slot, settings.channel, key};
    }
}

void ModuleMidi::end(Note& note, std::uint32_t offset) noexcept {
    if (note.id != 0 && sender_ != nullptr) {
        constexpr std::uint8_t usual_velocity = 64;
        sender_->add(note.port, {status(note_off, note.channel), note.key, usual_velocity}, offset,
                     true);
    }
    note = {};
}

void ModuleMidi::send_program(Settings& settings, std::uint32_t offset) noexcept {
    if (!settings.program_due) {
        return;
    }
    settings.program_due = false;
    if (settings.bank != core::MidiOutput::none) {
        const auto change = status(control_change, settings.channel);
        sender_->add(settings.port, {change, bank_select, high(settings.bank)}, offset);
        sender_->add(settings.port, {change, bank_select + long_controllers, low(settings.bank)},
                     offset);
    }
    if (settings.program != core::MidiOutput::none) {
        sender_->add(settings.port,
                     {status(program_change, settings.channel), low(settings.program)}, offset);
    }
}

void ModuleMidi::control(Settings& settings, std::uint8_t controller, std::int32_t value,
                         std::uint32_t offset, bool short_values) noexcept {
    if (!active(settings) || controller < first_controller) {
        return;
    }
    send_program(settings, offset);
    const auto fine = std::clamp(value / 2, 0, long_max);
    const auto channel = settings.channel;
    bool replaced = false;
    for (std::size_t i = 0; i < settings.bindings.size(); ++i) {
        if (settings.bindings.at(i) != controller) {
            continue;
        }
        replaced = true;
        if (i == program) {
            sender_->add(settings.port, {status(program_change, channel), high(fine)}, offset);
        } else if (i == pressure) {
            sender_->add(settings.port, {status(channel_pressure, channel), high(fine)}, offset);
        } else {
            sender_->add(settings.port, {status(pitch_bend_change, channel), low(fine), high(fine)},
                         offset);
        }
    }
    if (replaced) {
        return;
    }
    const auto number = static_cast<std::uint8_t>(controller - first_controller);
    const auto change = status(control_change, channel);
    sender_->add(settings.port, {change, number, high(fine)}, offset);
    if (number < long_controllers && !short_values) {
        sender_->add(settings.port,
                     {change, static_cast<std::uint8_t>(number + long_controllers), low(fine)},
                     offset);
    }
}

} // namespace tracker::engine
