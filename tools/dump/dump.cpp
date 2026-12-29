#include "dump/dump.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <iterator>
#include <string_view>

namespace tracker::dump {
namespace {

using core::Module;
using core::NoteEvent;
using core::Pattern;
using core::PatternClone;
using formats::printable;

template <typename... Args>
void add(std::string& out, std::format_string<Args...> format, Args&&... args) {
    std::format_to(std::back_inserter(out), format, std::forward<Args>(args)...);
}

/// Newer files pack four numbers into the version. 1.3b wrote 1.
std::string version_text(std::uint32_t version) {
    if (version < 0x01000000U) {
        return std::format("{}", version);
    }
    return std::format("{}.{}.{}.{}", version >> 24U, version >> 16U & 0xFFU, version >> 8U & 0xFFU,
                       version & 0xFFU);
}

void add_foreign(std::string& out, const std::vector<core::ForeignChunk>& chunks,
                 std::string_view indent) {
    if (chunks.empty()) {
        return;
    }
    add(out, "{}kept as is:", indent);
    for (const auto& chunk : chunks) {
        add(out, " {}({})", printable(std::string_view(chunk.id.data(), chunk.id.size())),
            chunk.data.size());
    }
    out += '\n';
}

void add_foreign(std::string& out, const std::vector<core::ForeignMember>& members,
                 std::string_view indent) {
    for (const auto& member : members) {
        add(out, "{}unknown member '{}'\n", indent, printable(member.name));
    }
}

void add_module(std::string& out, const Module& module) {
    const bool output = module.type.empty() && (module.flags & Module::flag_output) != 0;
    add(out, "{} \"{}\"", output ? "Output" : printable(module.type), printable(module.name));
    if ((module.flags & Module::flag_mute) != 0) {
        out += " muted";
    }
    if ((module.flags & Module::flag_solo) != 0) {
        out += " solo";
    }
    if ((module.flags & Module::flag_bypass) != 0) {
        out += " bypassed";
    }
    out += '\n';
    add(out, "      position {}, {} layer {}; flags {:X}; finetune {}; relative note {}\n",
        module.x, module.y, module.layer, module.flags, module.finetune, module.relative_note);
    if (std::ranges::any_of(module.inputs, [](auto link) { return link != Module::no_link; })) {
        out += "      inputs:";
        for (const auto input : module.inputs) {
            if (input != Module::no_link) {
                add(out, " {}", input);
            }
        }
        out += '\n';
    }
    if (std::ranges::any_of(module.input_ports, [](auto port) { return port > 0; })) {
        out += "      input ports:";
        for (const auto port : module.input_ports) {
            add(out, " {}", port);
        }
        out += '\n';
    }
    if (std::ranges::any_of(module.input_targets, [](auto target) { return target != 0; })) {
        out += "      input targets:";
        for (const auto target : module.input_targets) {
            add(out, " {}", target);
        }
        out += '\n';
    }
    if (!module.controllers.empty()) {
        out += "      controllers:";
        for (const auto value : module.controllers) {
            add(out, " {}", value);
        }
        out += '\n';
    }
    if (module.midi_notes != core::MidiNotes{}) {
        using When = core::MidiNotes::When;
        const auto [when, channel] = module.midi_notes;
        add(out, "      notes from MIDI: {}, channel {}\n",
            when == When::always  ? "always"
            : when == When::never ? "never"
                                  : "when selected",
            channel == core::MidiNotes::any_channel ? std::string("any") : std::to_string(channel));
    }
    if (const auto& device = module.midi_output; !device.port.empty()) {
        add(out, "      plays MIDI device: \"{}\", channel {}, bank {}, program {}\n",
            formats::printable(device.port), device.channel, device.bank, device.program);
    }
    for (const auto& control : module.midi_controls) {
        add(out, "      controller {} from MIDI controller {}, channel {}: {} to {}\n",
            control.controller, control.number,
            control.channel == 0 ? std::string("any") : std::to_string(control.channel),
            control.first, control.last);
    }
    if (!module.data.empty()) {
        out += "      data:";
        for (const auto& data : module.data) {
            add(out, " #{}({} bytes)", data.index, data.bytes.size());
        }
        out += '\n';
    }
    add_foreign(out, module.foreign, "      ");
    add_foreign(out, module.foreign_members, "      ");
}

std::string note_text(std::uint8_t note) {
    constexpr std::array<std::string_view, 12> names{"C-", "C#", "D-", "D#", "E-", "F-",
                                                     "F#", "G-", "G#", "A-", "A#", "B-"};
    if (note == 0) {
        return "---";
    }
    if (note == NoteEvent::note_off) {
        return "OFF";
    }
    if (note > NoteEvent::note_off) {
        return std::format("c{:02X}", note);
    }
    // Notes 121 to 127 are in the eleventh octave, shown as A like SunVox's hexadecimal columns.
    return std::format("{}{:X}", names[(note - 1U) % 12U], (note - 1U) / 12U);
}

/// Prints only lines that contain something.
void add_events(std::string& out, const Pattern& pattern) {
    if (pattern.tracks == 0) {
        return;
    }
    for (std::size_t start = 0; start < pattern.events.size(); start += pattern.tracks) {
        const auto end = std::min(start + pattern.tracks, pattern.events.size());
        const auto first = pattern.events.begin() + static_cast<std::ptrdiff_t>(start);
        const auto last = pattern.events.begin() + static_cast<std::ptrdiff_t>(end);
        if (std::all_of(first, last, [](const auto& event) { return event == NoteEvent{}; })) {
            continue;
        }
        add(out, "      {:4}", start / pattern.tracks);
        for (auto event = first; event != last; ++event) {
            add(out, " | {} {:02X} {:04X} {:02X}{:02X} {:04X}", note_text(event->note),
                event->velocity, event->module, event->controller, event->effect, event->value);
        }
        out += '\n';
    }
}

} // namespace

std::string describe(const core::Project& project, bool with_events) {
    std::string out;
    add(out, "Song \"{}\"\n", printable(project.name));
    add(out, "  version {}", version_text(project.version));
    if (project.base_version != 0) {
        add(out, ", started in {}", version_text(project.base_version));
    }
    if (project.flags != 0) {
        add(out, ", flags {:X}{}", project.flags,
            project.has_supertracks() ? " (supertracks)" : "");
    }
    add(out, "\n  {} BPM, {} ticks per line, global volume {}\n", project.bpm,
        project.ticks_per_line, project.global_volume);
    if (project.restart_line != 0) {
        add(out, "  repeats from line {}\n", project.restart_line);
    }
    add_foreign(out, project.foreign, "  ");
    add_foreign(out, project.foreign_members, "  ");
    for (const auto& file : project.foreign_files) {
        add(out, "  unknown file '{}' ({} bytes)\n", printable(file.path), file.data.size());
    }

    const auto module_count = std::ranges::count_if(
        project.modules, [](const auto& module) { return module.has_value(); });
    add(out, "\nModules: {} in {} slots\n", module_count, project.modules.size());
    for (std::size_t slot = 0; slot < project.modules.size(); ++slot) {
        if (project.modules[slot]) {
            add(out, "  {:3} ", slot);
            add_module(out, *project.modules[slot]);
        }
    }

    const auto pattern_count =
        std::ranges::count_if(project.patterns, [](const auto& slot) { return !slot.empty(); });
    add(out, "\nPatterns: {} in {} slots\n", pattern_count, project.patterns.size());
    for (std::size_t index = 0; index < project.patterns.size(); ++index) {
        const auto& slot = project.patterns[index];
        if (slot.empty()) {
            continue;
        }
        add(out, "  {:3} line {}, y {}{}{}: ", index, slot.x, slot.y,
            (slot.flags & core::PatternSlot::flag_mute) != 0 ? ", mute" : "",
            (slot.flags & core::PatternSlot::flag_solo) != 0 ? ", solo" : "");
        if (const auto* clone = std::get_if<PatternClone>(&slot.content)) {
            add(out, "clone of {}\n", clone->source);
        } else if (const auto* pattern = std::get_if<Pattern>(&slot.content)) {
            add(out, "\"{}\" {} tracks, {} lines{}\n", printable(pattern->name), pattern->tracks,
                pattern->lines,
                (pattern->appearance & Pattern::flag_keep_notes) != 0 ? ", keeps its notes" : "");
            if (with_events) {
                add_events(out, *pattern);
            }
        } else {
            out += "no pattern\n";
        }
        add_foreign(out, slot.foreign, "      ");
        add_foreign(out, slot.foreign_members, "      ");
    }
    return out;
}

std::string describe(const formats::SunvoxModuleFile& file) {
    std::string out;
    out += "Module file";
    if (file.version != 0) { // Only in SunVox's files.
        add(out, ", version {}", version_text(file.version));
    }
    out += "\n      ";
    add_module(out, file.module);
    return out;
}

std::string describe(const std::vector<formats::ImportIssue>& issues) {
    if (issues.empty()) {
        return "\nNo issues.\n";
    }
    std::string out;
    const auto section = [&](formats::IssueKind kind, std::string_view title) {
        bool first = true;
        for (const auto& issue : issues) {
            if (issue.kind != kind) {
                continue;
            }
            if (first) {
                add(out, "\n{}:\n", title);
                first = false;
            }
            add(out, "  {}", issue.message);
            if (issue.count > 1) {
                add(out, " ({} times)", issue.count);
            }
            if (issue.offset != 0) {
                add(out, " at byte {}", issue.offset);
            }
            out += '\n';
        }
    };
    section(formats::IssueKind::damaged, "Damaged");
    section(formats::IssueKind::unsupported, "Not supported");
    section(formats::IssueKind::unknown, "Not understood, but kept");
    return out;
}

} // namespace tracker::dump
