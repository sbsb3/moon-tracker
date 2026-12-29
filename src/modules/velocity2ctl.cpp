// Written from the description in the SunVox manual, and from what SunVox 2.1.4d does when it is
// used as a black box. docs/event-modules.md has the details and the guesses.

#include "modules/velocity2ctl.h"

#include "modules/event_tools.h"

namespace tracker::modules {

namespace {

enum NoteOffAction : std::uint8_t { nothing, go_to_min, go_to_max };

constexpr std::int32_t no_offset = 16384;

} // namespace

constinit const std::array<ControllerInfo, Velocity2Ctl::controller_count>
    Velocity2Ctl::controller_info{{
        {"note_off", "At note off", "nothing/go to OUT min/go to OUT max", 0, 2, 0,
         Scaling::numeric, Scope::module, 1},
        {"out_min", "OUT min", "", 0, 32768, 0, Scaling::level, Scope::module, 2},
        {"out_max", "OUT max", "", 0, 32768, 32768, Scaling::level, Scope::module, 3},
        {"out_offset", "OUT offset", "", 0, 32768, no_offset, Scaling::level, Scope::module, 4,
         false, no_offset},
        {"out_controller", "OUT controller", "", 0, 255, 0, Scaling::numeric, Scope::module, 5},
    }};

void Velocity2Ctl::prepare(const PrepareInfo& /*info*/) { notes_.clear(); }

unsigned Velocity2Ctl::process(const ProcessArgs& args) noexcept {
    const auto send = [&](std::int32_t velocity, std::uint32_t offset) {
        if (args.event_output != nullptr) {
            const auto level = velocity * (automation_max / max_velocity);
            const auto value = between(values_[out_min], values_[out_max], level) +
                               values_[out_offset] - no_offset;
            const auto [low, high] = std::minmax(values_[out_min], values_[out_max]);
            args.event_output->automate(EventOutput::all_ports,
                                        static_cast<std::uint8_t>(values_[out_controller]),
                                        std::clamp(value, low, high), offset);
        }
    };
    const auto release = [&](std::uint32_t offset) {
        if (values_[note_off_action] != nothing) {
            send(values_[note_off_action] == go_to_max ? max_velocity : 0, offset);
        }
    };
    for (const auto& event : args.events) {
        switch (event.type) {
        case EventType::note_on:
            notes_.add(event.note, event.velocity);
            send(event.velocity, event.offset);
            break;
        case EventType::velocity:
            if (notes_.change(event.note, event.velocity)) {
                send(event.velocity, event.offset);
            }
            break;
        case EventType::note_off: {
            const bool latest = notes_.is_latest(event.note);
            notes_.remove(event.note);
            if (const auto* before = notes_.latest(); latest && before != nullptr) {
                send(before->value, event.offset);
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

} // namespace tracker::modules
