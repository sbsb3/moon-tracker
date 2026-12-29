#include "core/project.h"

#include <algorithm>

namespace tracker::core {

NoteEvent Pattern::event_at(std::uint32_t track, std::uint32_t line) const noexcept {
    if (track >= tracks || line >= lines) {
        return {};
    }
    const std::uint64_t index = std::uint64_t{line} * tracks + track;
    return index < events.size() ? events[static_cast<std::size_t>(index)] : NoteEvent{};
}

std::int32_t PatternSlot::row() const noexcept {
    const auto place = std::int64_t{y} + supertrack_height / 2;
    const auto row = place / supertrack_height;
    return static_cast<std::int32_t>(place % supertrack_height < 0 ? row - 1 : row);
}

std::int32_t PatternSlot::supertrack() const noexcept {
    return std::clamp(row(), 0, max_supertracks - 1);
}

const Pattern* Project::pattern_for_slot(std::size_t slot) const noexcept {
    if (slot >= patterns.size()) {
        return nullptr;
    }
    if (const auto* clone = std::get_if<PatternClone>(&patterns[slot].content)) {
        // One step only: a clone of a clone is invalid, and could be a cycle.
        if (clone->source < 0 || static_cast<std::size_t>(clone->source) >= patterns.size()) {
            return nullptr;
        }
        slot = static_cast<std::size_t>(clone->source);
    }
    return std::get_if<Pattern>(&patterns[slot].content);
}

bool Project::has_solo_pattern() const noexcept {
    return std::ranges::any_of(patterns, [](const PatternSlot& slot) {
        return slot.content.index() != 0 && (slot.flags & PatternSlot::flag_solo) != 0;
    });
}

bool Project::has_module(std::int64_t slot) const noexcept {
    return slot >= 0 && static_cast<std::uint64_t>(slot) < modules.size() &&
           modules[static_cast<std::size_t>(slot)].has_value();
}

} // namespace tracker::core
