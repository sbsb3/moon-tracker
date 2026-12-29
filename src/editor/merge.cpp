#include "editor/merge.h"

#include "core/edit.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <utility>
#include <variant>

namespace tracker::editor {

namespace {

using core::PatternSlot;

/// The rows of the timeline that patterns lie in, from the first to the last.
struct Rows {
    std::int64_t first = 0;
    std::int64_t last = 0;
};

std::optional<Rows> rows_of(const core::Project& project) {
    constexpr std::int64_t row = PatternSlot::supertrack_height;
    std::optional<Rows> result;
    for (std::size_t slot = 0; slot < project.patterns.size(); ++slot) {
        const auto* const pattern = project.pattern_for_slot(slot);
        if (pattern == nullptr) {
            continue;
        }
        const auto& place = project.patterns[slot];
        const std::int64_t first = project.has_supertracks() ? place.supertrack() : place.row();
        const std::int64_t height = pattern->height == 0 ? row : pattern->height;
        const auto last = first + (std::min<std::int64_t>(height, 1024) - 1) / row;
        result = result ? Rows{std::min(result->first, first), std::max(result->last, last)}
                        : Rows{first, last};
    }
    return result;
}

/// Whether an effect concerns the whole song, not only its track or a module.
bool concerns_song(const core::NoteEvent& event) {
    switch (event.effect) {
    case 0x0F: // Not the time grid.
        return event.value < 0xF000;
    case 0x1F: // Tempo.
    case 0x30: // Stop.
    case 0x31: // Jump.
    case 0x34: // Options.
        return true;
    default:
        return event.note == core::NoteEvent::all_notes_off ||
               event.note == core::NoteEvent::stop_all;
    }
}

bool has_song_effects(const core::Project& project) {
    return std::ranges::any_of(project.patterns, [](const PatternSlot& slot) {
        const auto* const pattern = std::get_if<core::Pattern>(&slot.content);
        return pattern != nullptr && std::ranges::any_of(pattern->events, concerns_song);
    });
}

bool has_solo_module(const core::Project& project) {
    return std::ranges::any_of(project.modules, [](const std::optional<core::Module>& module) {
        return module && (module->flags & core::Module::flag_solo) != 0;
    });
}

std::vector<std::string> differences(const core::Project& project, const core::Project& other) {
    std::vector<std::string> notes;
    if (project.bpm != other.bpm || project.ticks_per_line != other.ticks_per_line) {
        notes.push_back(std::format("Its tempo was {} BPM with {} ticks per line, and is now {} "
                                    "with {}, as in the open song",
                                    other.bpm, other.ticks_per_line, project.bpm,
                                    project.ticks_per_line));
    }
    if (project.global_volume != other.global_volume) {
        notes.push_back(std::format("Its volume was {}, and is now {}, as in the open song",
                                    other.global_volume, project.global_volume));
    }
    if (project.has_supertracks() != other.has_supertracks()) {
        notes.emplace_back(project.has_supertracks()
                               ? "Its patterns share the tracks of a row now, as in the open song"
                               : "Its patterns don't share the tracks of a row any more");
    }
    if (has_song_effects(project) || has_song_effects(other)) {
        notes.emplace_back("Effects that change the tempo, jump or stop concern both songs now");
    }
    if (project.has_solo_pattern() || other.has_solo_pattern()) {
        notes.emplace_back("Some patterns are solo and silence those of the other song");
    }
    if (has_solo_module(project) || has_solo_module(other)) {
        notes.emplace_back("Some modules are solo and silence those of the other song");
    }
    return notes;
}

/// Places the new modules below the others, so that they don't lie on top of each other.
std::int32_t distance_below(const core::Project& project, const core::ModuleClip& clip) {
    constexpr std::int64_t gap = 128;
    std::optional<std::int64_t> lowest;
    for (const auto& module : project.modules) {
        if (module) {
            lowest = std::max<std::int64_t>(lowest.value_or(module->y), module->y);
        }
    }
    if (!lowest || clip.modules.empty()) {
        return 0;
    }
    const std::int64_t top = std::ranges::min_element(clip.modules, {}, &core::Module::y)->y;
    constexpr std::int64_t farthest = core::EditLimits::position;
    return static_cast<std::int32_t>(std::clamp(*lowest + gap - top, -farthest, farthest));
}

} // namespace

Merged merge_project(core::Project& project, const core::Project& other, std::int32_t line) {
    Merged result;
    auto next = project;
    std::vector<std::size_t> from; // The slots of the modules that are copied.
    for (std::size_t slot = 1; slot < other.modules.size(); ++slot) {
        if (other.modules[slot]) {
            from.push_back(slot);
        }
    }
    const auto modules = core::copy_modules(other, from);
    result.modules = core::paste_modules(next, modules, 0, distance_below(next, modules));
    if (result.modules.size() != from.size()) {
        return {};
    }
    std::vector<std::size_t> numbers(other.modules.size()); // By slot. 0 stays the output.
    for (std::size_t i = 0; i < from.size(); ++i) {
        numbers[from[i]] = result.modules[i];
        if (core::connected(other, from[i], 0)) {
            core::connect(next, result.modules[i], 0);
        }
    }

    std::vector<std::size_t> slots;
    for (std::size_t slot = 0; slot < other.patterns.size(); ++slot) {
        if (other.pattern_for_slot(slot) != nullptr) {
            slots.push_back(slot);
        }
    }
    auto patterns = core::copy_patterns(other, slots);
    // Events for modules that don't exist must not reach one of the others, so they get a slot that
    // stays empty.
    const auto nowhere = next.modules.size();
    for (std::size_t i = 0; i < patterns.patterns.size(); ++i) {
        auto& slot = patterns.patterns[i];
        slot.foreign = other.patterns[slots[i]].foreign;
        slot.foreign_members = other.patterns[slots[i]].foreign_members;
        if (other.has_supertracks()) {
            // Rows beyond the first and the last share these, also after they are moved.
            slot.y += (slot.supertrack() - slot.row()) * PatternSlot::supertrack_height;
        }
        auto* const pattern = std::get_if<core::Pattern>(&slot.content);
        if (pattern == nullptr) {
            continue;
        }
        for (auto& event : pattern->events) {
            if (event.module <= 1) {
                continue; // None, or the output.
            }
            const auto old = event.module - std::size_t{1};
            const auto number = old < numbers.size() && numbers[old] != 0 ? numbers[old] : nowhere;
            if (number + 1 >= core::EditLimits::slots) {
                return {};
            }
            if (number >= next.modules.size()) {
                next.modules.resize(number + 1);
            }
            event.module = static_cast<std::uint16_t>(number + 1);
        }
    }
    std::int32_t down = 0;
    if (const auto ours = rows_of(next), theirs = rows_of(other); ours && theirs) {
        constexpr std::int64_t farthest = core::EditLimits::position;
        down = static_cast<std::int32_t>(
            std::clamp((ours->last + 1 - theirs->first) * PatternSlot::supertrack_height, -farthest,
                       farthest));
    }
    result.patterns = core::paste_patterns(next, patterns, line, down);
    if (result.patterns.size() != slots.size()) {
        return {};
    }
    if (!slots.empty()) {
        result.notes = differences(project, other);
        if (next.has_supertracks() && std::ranges::any_of(result.patterns, [&](std::size_t slot) {
                return next.patterns[slot].row() >= PatternSlot::max_supertracks;
            })) {
            result.notes.push_back(
                std::format("There are more than {} rows. The patterns below share the last one",
                            PatternSlot::max_supertracks));
        }
    }
    result.done = true;
    project = std::move(next);
    return result;
}

} // namespace tracker::editor
