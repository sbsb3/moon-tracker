#include "formats/project_check.h"

#include "core/links.h"
#include "formats/project_file.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <variant>

namespace tracker::formats {
namespace {

using core::Module;
using core::NoteEvent;
using core::Pattern;
using core::PatternClone;

constexpr auto planned_modules = std::to_array<std::string_view>({"ADSR",
                                                                  "Amplifier",
                                                                  "Analog generator",
                                                                  "Compressor",
                                                                  "Ctl2Note",
                                                                  "DC Blocker",
                                                                  "Delay",
                                                                  "Distortion",
                                                                  "DrumSynth",
                                                                  "Echo",
                                                                  "EQ",
                                                                  "Feedback",
                                                                  "FFT",
                                                                  "Filter",
                                                                  "Filter Pro",
                                                                  "Flanger",
                                                                  "FM",
                                                                  "FMX",
                                                                  "Generator",
                                                                  "Glide",
                                                                  "Input",
                                                                  "Kicker",
                                                                  "LFO",
                                                                  "Loop",
                                                                  "MetaModule",
                                                                  "Modulator",
                                                                  "MultiCtl",
                                                                  "MultiSynth",
                                                                  "Pitch Detector",
                                                                  "Pitch shifter",
                                                                  "Pitch2Ctl",
                                                                  "Reverb",
                                                                  "Sampler",
                                                                  "Smooth",
                                                                  "Sound2Ctl",
                                                                  "SpectraVoice",
                                                                  "Velocity2Ctl",
                                                                  "Vibrato",
                                                                  "Vocal filter",
                                                                  "Vorbis player",
                                                                  "WaveShaper"});

/// What engine::Sequencer handles. docs/pattern-effects.md describes them.
constexpr bool is_supported_effect(std::size_t effect) {
    return (effect >= 0x01 && effect <= 0x0A) || effect == 0x0F ||
           (effect >= 0x11 && effect <= 0x15) || effect == 0x19 || effect == 0x1A ||
           effect == 0x1C || effect == 0x1D || effect == 0x1F ||
           (effect >= 0x20 && effect <= 0x29) || (effect >= 0x30 && effect <= 0x32) ||
           effect == 0x34 || effect == 0x35 || (effect >= 0x38 && effect <= 0x3D) ||
           (effect >= 0x40 && effect <= 0x5F);
}

constexpr bool is_supported_note(std::size_t note) {
    return note <= NoteEvent::stop_all || note == NoteEvent::set_pitch ||
           note == NoteEvent::previous_track || note == NoteEvent::stop_module;
}

void check_links(const core::Project& project, IssueList& issues) {
    for (const auto& module : project.modules) {
        if (!module) {
            continue;
        }
        for (std::size_t i = 0; i < module->inputs.size(); ++i) {
            const auto input = module->inputs[i];
            if (input != Module::no_link && !project.has_module(input)) {
                issues.damaged(std::format("link from missing module {}", input), 0);
            }
            if (const auto target = core::link_target(*module, i); !core::valid_target(target)) {
                issues.damaged(std::format("link to impossible controller {}", target), 0);
            }
        }
    }
}

class EventCheck {
public:
    explicit EventCheck(const core::Project& project) : project_(&project) {}

    void add(const Pattern& pattern) {
        for (const auto& event : pattern.events) {
            ++effects_[event.effect];
            ++notes_[event.note];
            if (event.module != 0 && !project_->has_module(event.module - 1)) {
                ++missing_modules_[event.module];
            }
        }
    }

    void report(IssueList& issues) const {
        for (std::size_t effect = 1; effect < effects_.size(); ++effect) {
            if (effects_[effect] > 0 && !is_supported_effect(effect)) {
                issues.add(IssueKind::unsupported, std::format("pattern effect {:02X}", effect), 0,
                           effects_[effect]);
            }
        }
        for (std::size_t note = NoteEvent::note_off + 1; note < notes_.size(); ++note) {
            if (notes_[note] > 0 && !is_supported_note(note)) {
                issues.add(IssueKind::unsupported, std::format("note command {}", note), 0,
                           notes_[note]);
            }
        }
        for (const auto& [module, count] : missing_modules_) {
            issues.damaged(std::format("event for missing module {}", module - 1), 0, count);
        }
    }

private:
    const core::Project* project_;
    std::array<std::size_t, 256> effects_{};
    std::array<std::size_t, 256> notes_{};
    std::map<std::uint16_t, std::size_t> missing_modules_;
};

} // namespace

bool is_planned_module(std::string_view type) noexcept {
    return std::ranges::find(planned_modules, type) != planned_modules.end();
}

void check_song_inside(const Module& module, IssueList& issues, std::uint32_t levels) {
    const auto* data = core::metamodule::find_song(module);
    if (data == nullptr || levels == 0) {
        return;
    }
    const auto place = std::format("in '{}': ", printable(module.name));
    const auto song = read_song(data->bytes, levels - 1);
    if (!song.value) {
        issues.damaged(place + song.error, 0);
    }
    for (const auto& issue : song.issues) {
        issues.add(issue.kind, place + issue.message, 0, issue.count);
    }
}

void check_project(const core::Project& project, IssueList& issues, std::uint32_t levels) {
    if (!project.has_module(0)) {
        issues.damaged("the song has no output module", 0);
    }
    check_links(project, issues);
    EventCheck events(project);
    for (std::size_t slot = 0; slot < project.patterns.size(); ++slot) {
        const auto& content = project.patterns[slot].content;
        if (const auto* pattern = std::get_if<Pattern>(&content)) {
            events.add(*pattern);
        } else if (const auto* clone = std::get_if<PatternClone>(&content);
                   clone && project.pattern_for_slot(slot) == nullptr) {
            issues.damaged(std::format("pattern {} clones slot {}, which isn't a pattern", slot,
                                       clone->source),
                           0);
        }
    }
    events.report(issues);
    for (const auto& module : project.modules) {
        if (module) {
            check_song_inside(*module, issues, levels);
        }
    }
}

} // namespace tracker::formats
