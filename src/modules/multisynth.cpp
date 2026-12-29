// Written from the description in the SunVox manual. The controllers' numbers, ranges and defaults,
// and the layout of the data, are those that Radiant Voices documents. docs/event-modules.md lists
// the guesses.

#include "modules/multisynth.h"

#include "modules/event_tools.h"

#include <cstdlib>

namespace tracker::modules {

namespace {

constexpr std::uint32_t velocity_by_key_block = 0;
constexpr std::uint8_t options_block = 1;
constexpr std::uint32_t velocity_by_velocity_block = 2;
constexpr std::uint32_t note_by_key_block = 3;

constexpr std::int32_t curve_max = 255;
constexpr std::int32_t lowest_note = 0x4000; ///< In the block of the pitch curve.

/// As SunVox stores them. 4 to 6 are kinds of random choice.
enum OutputMode : std::uint8_t {
    all,
    by_note,
    by_track,
    round_robin,
    random_port,
    random_port_2,
    random_without_repeats,
};

constexpr ControllerInfo switch_info(std::string_view id, std::string_view name,
                                     std::uint8_t number, std::uint8_t byte, std::uint8_t bit) {
    return {id,
            name,
            "off/on",
            0,
            1,
            0,
            Scaling::numeric,
            Scope::module,
            number,
            false,
            0,
            {options_block, byte, bit, 1}};
}

} // namespace

constinit const std::array<ControllerInfo, MultiSynth::controller_count>
    MultiSynth::controller_info{{
        {"transpose", "Transpose", "semitones", 0, 256, 128, Scaling::numeric, Scope::module, 1,
         false, 128},
        {"random_pitch", "Random pitch", "", 0, 4096, 0, Scaling::level, Scope::module, 2},
        {"velocity", "Velocity", "", 0, 256, 256, Scaling::level, Scope::module, 3},
        {"finetune", "Finetune", "", 0, 512, 256, Scaling::level, Scope::module, 4, false, 256},
        {"random_phase", "Random phase", "", 0, 32768, 0, Scaling::level, Scope::module, 5},
        {"random_velocity", "Random velocity", "", 0, 32768, 0, Scaling::level, Scope::module, 6},
        {"phase", "Phase", "", 0, 32768, 0, Scaling::level, Scope::module, 7},
        {"curve2_influence", "Curve2 influence", "", 0, 256, 256, Scaling::level, Scope::module, 8},
        switch_info("static_note", "Always play C5", 0x7F, 0, 0),
        switch_info("ignore_silent", "Ignore notes with velocity 0", 0x7E, 1, 0),
        switch_info("trigger", "Trigger (ignore note off)", 0x7C, 3, 0),
        switch_info("missed_note_offs", "Add missed note offs", 0x7B, 4, 0),
        switch_info("round_note", "Round the note", 0x7A, 4, 1),
        switch_info("round_pitch", "Round to the nearest pitch", 0x79, 4, 2),
        switch_info("record_scale", "Record the scale", 0x78, 4, 3),
        switch_info("note_difference", "Play the difference from the note", 0x76, 4, 5),
        {"output_mode",
         "Play",
         "all outputs/by note/by track/in turn/random 1/random 2/random 3",
         0,
         6,
         0,
         Scaling::numeric,
         Scope::module,
         0,
         false,
         0,
         {options_block, 4, 6, 3}},
    }};

MultiSynth::MultiSynth() {
    velocity_by_key_.fill(curve_max);
    for (std::size_t i = 0; i < velocities; ++i) {
        velocity_by_velocity_[i] = std::min(static_cast<std::int32_t>(i), curve_max);
    }
    for (std::size_t i = 0; i < keys; ++i) {
        note_by_key_[i] = static_cast<std::int32_t>(i) * semitone;
    }
}

void MultiSynth::load_data(std::span<const DataBlock> blocks, std::vector<std::string>& issues) {
    const auto read = [&](std::uint32_t block, auto& curve, std::size_t size, auto read_value) {
        const auto bytes = find_data(blocks, block);
        if (bytes.size() >= curve.size() * size) {
            for (std::size_t i = 0; i < curve.size(); ++i) {
                curve[i] = read_value(bytes, i * size);
            }
        } else if (!bytes.empty()) {
            issues.emplace_back("a curve is damaged");
        }
    };
    read(velocity_by_key_block, velocity_by_key_, 1, read_u8);
    read(velocity_by_velocity_block, velocity_by_velocity_, 1, read_u8);
    read(note_by_key_block, note_by_key_, 2,
         [](std::span<const std::byte> bytes, std::size_t offset) {
             return read_u16(bytes, offset) - lowest_note;
         });
}

void MultiSynth::prepare(const PrepareInfo& info) {
    random_ = Random(info.seed);
    voices_ = {};
    next_port_ = 0;
    scale_ = 0;
}

unsigned MultiSynth::process(const ProcessArgs& args) noexcept {
    if (args.event_output != nullptr) {
        for (const auto& event : args.events) {
            handle(event, *args.event_output);
        }
    }
    return 0;
}

void MultiSynth::handle(const Event& event, EventOutput& output) noexcept {
    switch (event.type) {
    case EventType::note_on:
        if (values_[record_scale] != 0) {
            add_to_scale(key_of(note_of(event.value)));
        } else if (event.velocity != 0 || values_[ignore_silent] == 0) {
            start(event, output);
        }
        break;
    case EventType::note_off:
        if (auto* voice = find(event.note); voice != nullptr && values_[trigger] == 0) {
            release(*voice, event.offset, output);
        }
        break;
    case EventType::pitch:
        if (const auto* voice = find(event.note)) {
            output.send(
                voice->port,
                pitch_event(event.note, output_note(*voice, note_of(event.value)), event.offset));
        }
        break;
    case EventType::velocity:
        if (const auto* voice = find(event.note)) {
            output.send(
                voice->port,
                velocity_event(event.note, output_velocity(*voice, event.velocity), event.offset));
        }
        break;
    case EventType::sample_offset:
    case EventType::relative_offset:
        if (const auto* voice = find(event.note)) {
            output.send(voice->port, event);
        }
        break;
    case EventType::controller:
        if (event.controller == record_scale && event.value != 0 && values_[record_scale] == 0) {
            scale_ = 0;
        }
        set_controller(event.controller, event.value);
        // Only one way of rounding at a time.
        if (event.controller == round_note && event.value != 0) {
            values_[round_pitch] = 0;
        } else if (event.controller == round_pitch && event.value != 0) {
            values_[round_note] = 0;
        }
        break;
    case EventType::all_notes_off:
    case EventType::stop:
        for (auto& voice : voices_) {
            release(voice, event.offset, output);
        }
        break;
    default:
        break;
    }
}

void MultiSynth::start(const Event& event, EventOutput& output) noexcept {
    if (output.port_count() == 0) {
        return;
    }
    const auto note = note_of(event.value);
    const auto key = key_of(note);
    if (values_[trigger] != 0) {
        for (auto& voice : voices_) {
            if (voice.key == key) {
                release(voice, event.offset, output);
            }
        }
    }
    auto& voice = free_voice();
    release(voice, event.offset, output);
    voice = {.note = event.note, .age = ++last_age_, .key = key, .start = note, .held = true};
    if (const auto range = values_[random_pitch]; range != 0) {
        voice.deviation =
            static_cast<std::int32_t>(random_.below(static_cast<std::uint32_t>(range) * 2 + 1)) -
            range;
    }
    if (values_[random_velocity] != 0) {
        voice.reduction = static_cast<std::int32_t>(
            random_.below(static_cast<std::uint32_t>(values_[random_velocity]) + 1));
    }
    voice.port = choose_port(event, key, output);
    output.send(voice.port,
                note_on_event(voice.note, output_note(voice, note),
                              output_velocity(voice, event.velocity), event.lane, event.offset));
    auto position = values_[phase];
    if (values_[random_phase] != 0) {
        position += static_cast<std::int32_t>(
            random_.below(static_cast<std::uint32_t>(values_[random_phase]) + 1));
    }
    if (position != 0) {
        output.send(voice.port, {.type = EventType::relative_offset,
                                 .offset = event.offset,
                                 .value = std::min(position, automation_max),
                                 .note = voice.note});
    }
}

void MultiSynth::release(Voice& voice, std::uint32_t offset, EventOutput& output) noexcept {
    if (voice.held) {
        voice.held = false;
        output.send(voice.port, note_off_event(voice.note, offset));
    }
}

MultiSynth::Voice* MultiSynth::find(NoteId note) noexcept {
    const auto voice = std::ranges::find(voices_, note, &Voice::note);
    return note == 0 || voice == voices_.end() ? nullptr : &*voice;
}

MultiSynth::Voice& MultiSynth::free_voice() noexcept {
    // The oldest one, but rather one that was released.
    return *std::ranges::min_element(
        voices_, {}, [](const Voice& voice) { return std::pair(voice.held, voice.age); });
}

std::uint32_t MultiSynth::choose_port(const Event& event, std::int32_t key,
                                      const EventOutput& output) noexcept {
    const auto count = output.port_count();
    std::size_t index = 0;
    switch (values_[output_mode]) {
    case by_note:
        index = static_cast<std::size_t>(key) % count;
        break;
    case by_track:
        index = static_cast<std::size_t>(event.lane & 0xFFFFFFFFU) % count;
        break;
    case round_robin: {
        // The next one without a note. There are more ports than voices, or few to look at.
        index = next_port_ % count;
        for (std::size_t i = 0; i < std::min(count, voices_.size() + 1); ++i) {
            const auto port = output.port((next_port_ + i) % count);
            // The voice of this note is held already, but has no port yet.
            const auto busy = [&](const Voice& voice) {
                return voice.held && voice.port == port && voice.note != event.note;
            };
            if (std::ranges::none_of(voices_, busy)) {
                index = (next_port_ + i) % count;
                break;
            }
        }
        next_port_ = index + 1;
        break;
    }
    case random_port:
    case random_port_2:
        index = random_.below(static_cast<std::uint32_t>(count));
        break;
    case random_without_repeats:
        if (last_port_ < count && count > 1) {
            index = random_.below(static_cast<std::uint32_t>(count - 1));
            index += index >= last_port_ ? 1 : 0;
        } else {
            index = random_.below(static_cast<std::uint32_t>(count));
        }
        last_port_ = index;
        break;
    default:
        return EventOutput::all_ports;
    }
    return output.port(index);
}

std::int32_t MultiSynth::output_note(const Voice& voice, std::int32_t note) const noexcept {
    // A slide goes on from the fixed note.
    const auto input = values_[static_note] != 0 ? c5 + note - voice.start : note;
    std::int32_t result = 0;
    if (values_[round_pitch] != 0) {
        const auto key = key_of(input);
        result = note_by_key_[static_cast<std::size_t>(key)];
        for (const auto other : {key - 1, key + 1}) {
            if (other >= 0 && other < static_cast<std::int32_t>(keys)) {
                const auto candidate = note_by_key_[static_cast<std::size_t>(other)];
                if (std::abs(candidate - input) < std::abs(result - input)) {
                    result = candidate;
                }
            }
        }
    } else {
        result = curve_at(values_[round_note] != 0 ? key_of(input) * semitone : input);
    }
    result += (values_[transpose] - controller_info[transpose].zero) * semitone +
              values_[finetune] - controller_info[finetune].zero + voice.deviation;
    return values_[note_difference] != 0 ? result - input + c5 : result;
}

std::int32_t MultiSynth::output_velocity(const Voice& voice,
                                         std::int32_t velocity_in) const noexcept {
    auto result = velocity_in * values_[velocity] / max_velocity;
    result = static_cast<std::int32_t>(std::int64_t{result} * (automation_max - voice.reduction) /
                                       automation_max);
    result = result * velocity_by_key_[static_cast<std::size_t>(voice.key)] / curve_max;
    const auto point = std::clamp(result, 0, max_velocity);
    const auto stored = velocity_by_velocity_[static_cast<std::size_t>(point)];
    const auto curved = stored == curve_max ? max_velocity : stored;
    return (result * (256 - values_[curve2_influence]) + curved * values_[curve2_influence]) / 256;
}

std::int32_t MultiSynth::curve_at(std::int32_t note) const noexcept {
    constexpr auto last = static_cast<std::int32_t>(keys - 1) * semitone;
    if (note < 0) {
        return note_by_key_.front() + note;
    }
    if (note >= last) {
        return note_by_key_.back() + note - last;
    }
    const auto key = static_cast<std::size_t>(note / semitone);
    return note_by_key_[key] +
           (note_by_key_[key + 1] - note_by_key_[key]) * (note % semitone) / semitone;
}

void MultiSynth::add_to_scale(std::int32_t key) noexcept {
    scale_ |= 1U << static_cast<unsigned>(key % 12);
    for (std::int32_t i = 0; i < static_cast<std::int32_t>(keys); ++i) {
        note_by_key_[static_cast<std::size_t>(i)] = nearest_in_scale(scale_, i) * semitone;
    }
}

} // namespace tracker::modules
