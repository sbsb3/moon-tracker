// Written from the description in the SunVox manual, and from what SunVox 2.1.4d does when it is
// used as a black box. docs/event-modules.md has the details and the guesses.

#include "modules/pitch2ctl.h"

#include "modules/event_tools.h"

#include <cmath>

namespace tracker::modules {

namespace {

enum Mode : std::uint8_t { frequency, linear };
enum NoteOffAction : std::uint8_t { nothing, go_to_min, go_to_max };

constexpr double lowest_frequency = 16.3339; ///< Of note 0.

} // namespace

constinit const std::array<ControllerInfo, Pitch2Ctl::controller_count> Pitch2Ctl::controller_info{{
    {"mode", "Mode", "frequency/pitch", 0, 1, 0, Scaling::numeric, Scope::module, 1},
    {"note_off", "At note off", "nothing/go to OUT min/go to OUT max", 0, 2, 0, Scaling::numeric,
     Scope::module, 2},
    {"first_note", "First note", "", 0, 256, 0, Scaling::numeric, Scope::module, 3},
    {"range", "Range", "semitones", 0, 256, 120, Scaling::numeric, Scope::module, 4},
    {"out_min", "OUT min", "", 0, 32768, 0, Scaling::level, Scope::module, 5},
    {"out_max", "OUT max", "", 0, 32768, 32768, Scaling::level, Scope::module, 6},
    {"out_controller", "OUT controller", "", 0, 255, 0, Scaling::numeric, Scope::module, 7},
}};

void Pitch2Ctl::prepare(const PrepareInfo& /*info*/) { notes_.clear(); }

unsigned Pitch2Ctl::process(const ProcessArgs& args) noexcept {
    const auto send = [&](std::int32_t level, std::uint32_t offset) {
        if (args.event_output != nullptr) {
            args.event_output->automate(EventOutput::all_ports,
                                        static_cast<std::uint8_t>(values_[out_controller]),
                                        between(values_[out_min], values_[out_max], level), offset);
        }
    };
    const auto send_pitch = [&](std::int32_t pitch, std::uint32_t offset) {
        if (values_[mode] != frequency) {
            send(level_of(pitch), offset);
        } else if (args.event_output != nullptr) {
            args.event_output->set_hertz(
                EventOutput::all_ports, static_cast<std::uint8_t>(values_[out_controller]),
                hertz_of(pitch), values_[out_min], values_[out_max], offset);
        }
    };
    const auto release = [&](std::uint32_t offset) {
        if (values_[note_off_action] != nothing) {
            send(values_[note_off_action] == go_to_max ? automation_max : 0, offset);
        }
    };
    for (const auto& event : args.events) {
        switch (event.type) {
        case EventType::note_on:
            notes_.add(event.note, event.value);
            send_pitch(event.value, event.offset);
            break;
        case EventType::pitch:
            if (notes_.change(event.note, event.value)) {
                send_pitch(event.value, event.offset);
            }
            break;
        case EventType::note_off: {
            const bool latest = notes_.is_latest(event.note);
            notes_.remove(event.note);
            if (const auto* before = notes_.latest(); latest && before != nullptr) {
                send_pitch(before->value, event.offset);
            } else if (latest) {
                release(event.offset);
            }
            break;
        }
        case EventType::all_notes_off:
        case EventType::stop:
            if (notes_.latest() != nullptr) {
                notes_.clear();
                release(event.offset);
            }
            break;
        case EventType::controller:
            set_controller(event.controller, event.value);
            break;
        default:
            break;
        }
    }
    return 0;
}

std::int32_t Pitch2Ctl::hertz_of(std::int32_t pitch) noexcept {
    const double hertz = lowest_frequency * std::exp2(static_cast<double>(note_of(pitch)) / octave);
    return static_cast<std::int32_t>(std::min(hertz, static_cast<double>(automation_max)));
}

std::int32_t Pitch2Ctl::level_of(std::int32_t pitch) const noexcept {
    const auto distance = note_of(pitch) - values_[first_note] * semitone;
    if (distance <= 0 || values_[range] == 0) {
        return distance < 0 ? 0 : (values_[range] == 0 ? automation_max : 0);
    }
    return static_cast<std::int32_t>(std::min<std::int64_t>(
        std::int64_t{distance} * automation_max / (values_[range] * semitone), automation_max));
}

} // namespace tracker::modules
