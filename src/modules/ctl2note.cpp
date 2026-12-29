// Written from the description in the SunVox manual, and from what SunVox 2.1.4d does when it is
// used as a black box. docs/event-modules.md has the details and the guesses.

#include "modules/ctl2note.h"

#include "modules/event_tools.h"

namespace tracker::modules {

namespace {

enum NoteOn : std::uint8_t { never_on, on_change };
enum NoteOff : std::uint8_t { never_off, at_min, at_max };

} // namespace

constinit const std::array<ControllerInfo, Ctl2Note::controller_count> Ctl2Note::controller_info{{
    {"pitch", "Pitch", "", 0, 32768, 0, Scaling::level, Scope::module, 1},
    {"first_note", "First note", "", 0, 120, 0, Scaling::numeric, Scope::module, 2},
    {"range", "Range", "semitones", 0, 120, 120, Scaling::numeric, Scope::module, 3},
    {"transpose", "Transpose", "semitones", 0, 256, 128, Scaling::numeric, Scope::module, 4, false,
     128},
    {"finetune", "Finetune", "", 0, 512, 256, Scaling::level, Scope::module, 5, false, 256},
    {"velocity", "Velocity", "", 0, 256, 256, Scaling::level, Scope::module, 6},
    {"state", "State", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 7},
    {"note_on", "Note on", "never/when the pitch changes", 0, 1, 1, Scaling::numeric, Scope::module,
     8},
    {"note_off", "Note off", "never/at the lowest pitch/at the highest pitch", 0, 2, 1,
     Scaling::numeric, Scope::module, 9},
    {"record", "Record notes", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 10},
}};

void Ctl2Note::prepare(const PrepareInfo& /*info*/) { sounding_ = false; }

unsigned Ctl2Note::process(const ProcessArgs& args) noexcept {
    for (const auto& event : args.events) {
        if (args.event_output == nullptr) {
            break;
        }
        if (event.type == EventType::controller) {
            change(event, *args.event_output);
        } else if (event.type == EventType::all_notes_off || event.type == EventType::stop) {
            release(event.offset, *args.event_output);
        }
    }
    return 0;
}

void Ctl2Note::change(const Event& event, EventOutput& output) noexcept {
    set_controller(event.controller, event.value);
    switch (event.controller) {
    case pitch: {
        const auto value = values_[pitch];
        if ((values_[note_off] == at_min && value == 0) ||
            (values_[note_off] == at_max && value == automation_max)) {
            release(event.offset, output);
        } else if (values_[note_on] == on_change) {
            if (sounding_) {
                move(event.offset, output);
            } else {
                start(event.offset, output);
            }
        }
        break;
    }
    case first_note:
    case range:
    case transpose:
    case finetune:
        // Without "note on", a note keeps the pitch that it began with.
        if (sounding_ && values_[note_on] == on_change) {
            move(event.offset, output);
        }
        break;
    case velocity:
        if (sounding_) {
            output.send(EventOutput::all_ports,
                        velocity_event(last_note_, values_[velocity], event.offset));
        }
        break;
    case state:
        if (values_[state] == 0) {
            release(event.offset, output);
        } else if (!sounding_) {
            start(event.offset, output);
        }
        break;
    default:
        break;
    }
}

void Ctl2Note::start(std::uint32_t offset, EventOutput& output) noexcept {
    release(offset, output);
    sounding_ = true;
    values_[state] = 1;
    sent_ = note();
    output.send(EventOutput::all_ports,
                note_on_event(++last_note_, sent_, values_[velocity], live_lane, offset));
}

void Ctl2Note::release(std::uint32_t offset, EventOutput& output) noexcept {
    if (sounding_) {
        sounding_ = false;
        output.send(EventOutput::all_ports, note_off_event(last_note_, offset));
    }
    values_[state] = 0;
}

void Ctl2Note::move(std::uint32_t offset, EventOutput& output) noexcept {
    if (const auto to = note(); to != sent_) {
        sent_ = to;
        output.send(EventOutput::all_ports, pitch_event(last_note_, to, offset));
    }
}

std::int32_t Ctl2Note::note() const noexcept {
    return (values_[first_note] + values_[transpose] - controller_info[transpose].zero) * semitone +
           between(0, values_[range] * semitone, values_[pitch]) + values_[finetune] -
           controller_info[finetune].zero;
}

} // namespace tracker::modules
