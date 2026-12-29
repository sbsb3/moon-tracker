#include "engine/midi_player.h"

#include <algorithm>

namespace tracker::engine {

namespace {

enum Status : std::uint8_t {
    note_off = 0x80,
    note_on_status = 0x90,
    control_change = 0xB0,
    pitch_bend = 0xE0,
    system = 0xF0,
};

enum Control : std::uint8_t {
    sustain_pedal = 64,
    all_sound_off = 120,
    all_notes_off = 123, ///< So do the mode messages after it.
};

constexpr std::int32_t data_max = 127;
constexpr std::int32_t bend_center = 0x2000;
constexpr std::int32_t bend_range = 2 * 256; ///< Two semitones, the usual default.

} // namespace

bool MidiMap::add_notes(std::size_t channel, std::uint32_t module) noexcept {
    for (auto& layer : note_modules.at(channel)) {
        if (layer == module) {
            return true;
        }
        if (layer == no_module) {
            layer = module;
            return true;
        }
    }
    return false;
}

void MidiMap::add_notes(std::uint32_t module) noexcept {
    for (std::size_t channel = 0; channel < channels; ++channel) {
        add_notes(channel, module);
    }
}

void MidiPlayer::handle(const MidiMessage& message, Engine& engine) noexcept {
    const auto [status, first, second] = message.bytes;
    if (message.size != 3 || status < note_off || status >= system || first > data_max ||
        second > data_max) {
        return; // Every message used here has two data bytes.
    }
    const std::size_t number = status & 0x0FU;
    auto& channel = channels_[number];
    switch (status & 0xF0U) {
    case note_on_status:
        if (second != 0) {
            note_on(number, first, second, engine);
            break;
        }
        [[fallthrough]]; // Velocity 0 is a note off.
    case note_off:
        for (auto& note : notes_) {
            if (note.id != 0 && note.channel == number && note.key == first) {
                note.pressed = false;
                if (!channel.pedal) {
                    release(note, engine);
                }
            }
        }
        break;
    case control_change:
        control(number, first, second, engine);
        break;
    case pitch_bend:
        channel.bend = ((second << 7 | first) - bend_center) * bend_range / bend_center;
        for (const auto& note : notes_) {
            if (note.id != 0 && note.channel == number) {
                engine.bend_note(note.module, note.key, channel.bend, note.id);
            }
        }
        break;
    default:
        break;
    }
}

void MidiPlayer::note_on(std::size_t channel, std::uint8_t key, std::uint8_t velocity,
                         Engine& engine) noexcept {
    for (auto& note : notes_) {
        if (note.id != 0 && note.channel == channel && note.key == key) {
            release(note, engine);
        }
    }
    if (map_ == nullptr) {
        return;
    }
    for (const auto module : map_->note_modules[channel]) {
        if (module == MidiMap::no_module) {
            break;
        }
        // Free ones have the lowest number.
        auto& note = *std::ranges::min_element(notes_, {}, &Note::id);
        release(note, engine);
        note = {Engine::live_note | ++last_note_, module, static_cast<std::uint8_t>(channel), key,
                true};
        engine.note_on(module, key, velocity * modules::max_velocity / data_max,
                       channels_[channel].bend, note.id);
    }
}

void MidiPlayer::control(std::size_t channel, std::uint8_t number, std::uint8_t value,
                         Engine& engine) noexcept {
    auto& state = channels_[channel];
    if (number == all_sound_off || number >= all_notes_off) {
        state.pedal = false;
        release_all(channel, true, engine);
        return;
    }
    bool mapped = false;
    if (map_) {
        const auto count = std::min(map_->controllers.size(), MidiMap::max_controllers);
        for (std::size_t i = 0; i < count; ++i) {
            const auto& entry = map_->controllers[i];
            if (const auto mapped_value = entry.value_for(channel, number, value)) {
                mapped = true;
                engine.automate(entry.module, entry.controller, *mapped_value);
            }
        }
    }
    if (number == sustain_pedal && !mapped) {
        state.pedal = value >= 64;
        if (!state.pedal) {
            release_all(channel, false, engine);
        }
    }
}

void MidiPlayer::release(Note& note, Engine& engine) noexcept {
    if (note.id != 0) {
        engine.note_off(note.module, note.id);
    }
    note = {};
}

void MidiPlayer::release_all(std::size_t channel, bool pressed_too, Engine& engine) noexcept {
    for (auto& note : notes_) {
        if (note.id != 0 && note.channel == channel && (pressed_too || !note.pressed)) {
            release(note, engine);
        }
    }
}

void MidiPlayer::forget() noexcept { notes_.fill({}); }

} // namespace tracker::engine
