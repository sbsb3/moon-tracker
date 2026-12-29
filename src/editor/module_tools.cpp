#include "editor/module_tools.h"

#include <algorithm>
#include <random>

namespace tracker::editor {

namespace {

/// What stands before the first "_" of an ID.
std::string_view beginning(std::string_view id) { return id.substr(0, id.find('_')); }

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

} // namespace

bool is_listed(const modules::ControllerInfo& info) {
    return (info.sunvox_number != 0 || info.option.count != 0) && !info.id.starts_with("harmonic");
}

std::uint16_t pattern_value(const modules::ControllerInfo& info, std::int32_t value) {
    std::int64_t result = info.inverted ? std::int64_t{info.min} + info.max - value : value;
    if (info.scaling == modules::Scaling::level) {
        // Rounded up, because the engine rounds down.
        const std::int64_t range = std::int64_t{info.max} - info.min;
        const std::int64_t part = std::clamp<std::int64_t>(std::int64_t{value} - info.min, 0,
                                                           std::max<std::int64_t>(range, 0));
        result = range > 0 ? (part * modules::automation_max + range - 1) / range : 0;
    }
    return static_cast<std::uint16_t>(std::clamp<std::int64_t>(result, 0, 0xFFFF));
}

std::vector<core::Control> controls_of(const core::Module& module, const ModuleType& type) {
    std::vector<core::Control> controls;
    for (const auto& info : type.controllers) {
        if (is_listed(info) && info.sunvox_number != 0) {
            controls.push_back(
                {info.sunvox_number, pattern_value(info, controller_value(module, info))});
        }
    }
    return controls;
}

bool randomize(core::Module& module, const ModuleType& type, std::uint32_t seed) {
    std::mt19937 random(seed);
    bool any = false;
    for (const auto& info : type.controllers) {
        if (is_listed(info) && info.option.count == 0 && info.id != "volume" &&
            info.id != "record") {
            std::uniform_int_distribution<std::int32_t> values(info.min, info.max);
            set_controller(module, type, info, values(random));
            any = true;
        }
    }
    return any;
}

const core::MidiControl* midi_control(const core::Module& module, std::uint8_t controller) {
    const auto found =
        std::ranges::find(module.midi_controls, controller, &core::MidiControl::controller);
    return found == module.midi_controls.end() ? nullptr : &*found;
}

bool takes_midi(const modules::ControllerInfo& info) {
    return info.sunvox_number != 0 && info.option.count == 0;
}

bool takes_link(const modules::ControllerInfo& info) {
    return info.sunvox_number != 0 && !info.needs_prepare;
}

bool sends_values(const core::Module& module) {
    const auto* const type = find_module_type(module.type);
    return type != nullptr && type->descriptor->sends_values;
}

core::MidiControl make_midi_control(const modules::ControllerInfo& info, std::uint8_t channel,
                                    std::uint8_t number) {
    return {info.sunvox_number, channel, number, pattern_value(info, info.min),
            pattern_value(info, info.max)};
}

bool set_midi_control(core::Module& module, const core::MidiControl& control) {
    if (!control.valid()) {
        return false;
    }
    const auto found =
        std::ranges::find(module.midi_controls, control.controller, &core::MidiControl::controller);
    if (found == module.midi_controls.end()) {
        module.midi_controls.push_back(control);
    } else {
        *found = control;
    }
    return true;
}

bool remove_midi_control(core::Module& module, std::uint8_t controller) {
    return std::erase_if(module.midi_controls, [&](const auto& control) {
               return control.controller == controller;
           }) != 0;
}

std::vector<std::string> midi_ports(const core::Project& project) {
    std::vector<std::string> ports;
    for (const auto& module : project.modules) {
        if (module && !module->midi_output.port.empty()) {
            ports.push_back(module->midi_output.port);
        }
    }
    std::ranges::sort(ports);
    ports.erase(std::unique(ports.begin(), ports.end()), ports.end());
    return ports;
}

engine::MidiMap midi_map(const core::Project& project, std::size_t selected, std::uint8_t channel) {
    using core::MidiNotes;
    engine::MidiMap map;
    map.sync = {.transport = (project.sync & core::Project::sync_transport) != 0,
                .tempo = (project.sync & core::Project::sync_tempo) != 0,
                .position = (project.sync & core::Project::sync_position) != 0};
    const auto add = [&](std::size_t slot, std::uint8_t also) {
        const auto wanted = project.modules[slot]->midi_notes.channel;
        for (std::size_t i = 0; i < engine::MidiMap::channels; ++i) {
            const auto accepts = [&](std::uint8_t number) {
                return number == MidiNotes::any_channel || number == i + 1;
            };
            if (accepts(wanted) && accepts(also)) {
                map.add_notes(i, static_cast<std::uint32_t>(slot));
            }
        }
    };
    // The selected one comes first, so that there is always room for it.
    if (selected != 0 && project.has_module(static_cast<std::int64_t>(selected)) &&
        project.modules[selected]->midi_notes.when == MidiNotes::When::selected) {
        add(selected, channel);
    }
    for (std::size_t slot = 1; slot < project.modules.size(); ++slot) {
        if (project.modules[slot] &&
            project.modules[slot]->midi_notes.when == MidiNotes::When::always) {
            add(slot, MidiNotes::any_channel);
        }
    }
    for (std::size_t slot = 1; slot < project.modules.size(); ++slot) {
        if (!project.modules[slot]) {
            continue;
        }
        const auto& controls = project.modules[slot]->midi_controls;
        if (controls.empty()) {
            continue;
        }
        const auto type = module_type_of(*project.modules[slot]);
        // Imported songs may have the whole range of patterns for each controller. Those that take
        // values as they are would reach their end after a small part of the way.
        const auto within = [&](const core::MidiControl& control, std::uint16_t value) {
            if (type) {
                const auto info = std::ranges::find(type->controllers, control.controller,
                                                    &modules::ControllerInfo::sunvox_number);
                if (info != type->controllers.end() && info->scaling == modules::Scaling::numeric) {
                    return pattern_value(*info, info->from_automation(value));
                }
            }
            return value;
        };
        for (const auto& control : controls) {
            if (map.controllers.size() == engine::MidiMap::max_controllers) {
                return map;
            }
            if (control.valid()) {
                map.controllers.push_back(
                    {.channel = control.channel == 0
                                    ? engine::MidiMap::any_channel
                                    : static_cast<std::uint8_t>(control.channel - 1),
                     .number = control.number,
                     .module = static_cast<std::uint32_t>(slot),
                     .controller = control.controller,
                     .first = within(control, control.first),
                     .last = within(control, control.last)});
            }
        }
    }
    return map;
}

std::vector<std::size_t> controller_groups(std::span<const modules::ControllerInfo> controllers) {
    const auto alike = [&](std::size_t a, std::size_t b) {
        return b < controllers.size() &&
               beginning(controllers[a].id) == beginning(controllers[b].id);
    };
    std::vector<std::size_t> groups;
    std::size_t group = 0;
    bool was_named = false; // The one before shares its beginning with a neighbour.
    for (std::size_t i = 0; i < controllers.size(); ++i) {
        const bool continues = i > 0 && alike(i - 1, i);
        const bool named = continues || alike(i, i + 1);
        if (i > 0 && !continues && (named || was_named)) {
            ++group;
        }
        groups.push_back(group);
        was_named = named;
    }
    return groups;
}

std::size_t neighbour_module(const core::Project& project, std::size_t from, bool forward,
                             bool only_synths) {
    const auto count = project.modules.size();
    for (std::size_t step = 1; step < count; ++step) {
        const auto slot = (from + (forward ? step : count - step)) % count;
        const auto& module = project.modules[slot];
        if (!module) {
            continue;
        }
        const auto* const type = only_synths ? find_module_type(module->type) : nullptr;
        if (!only_synths ||
            (type != nullptr && type->descriptor->category == modules::Category::synth)) {
            return slot;
        }
    }
    return from;
}

bool unmute_all(core::Project& project) {
    constexpr auto silencing = core::Module::flag_mute | core::Module::flag_solo;
    bool any = false;
    for (auto& module : project.modules) {
        if (module && (module->flags & silencing) != 0) {
            module->flags &= ~silencing;
            any = true;
        }
    }
    return any;
}

std::size_t wave_start(std::span<const float> wave, std::size_t shown) {
    if (shown >= wave.size()) {
        return 0;
    }
    const auto last = wave.size() - shown;
    for (std::size_t i = last; i > 0; --i) {
        if (wave[i - 1] < 0.0F && wave[i] >= 0.0F) {
            return i;
        }
    }
    return last;
}

bool contains_text(std::string_view text, std::string_view wanted) {
    return !std::ranges::search(text, wanted, {}, lower, lower).empty() || wanted.empty();
}

} // namespace tracker::editor
