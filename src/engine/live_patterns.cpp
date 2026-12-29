#include "engine/live_patterns.h"

#include "modules/random.h"

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <utility>
#include <variant>

namespace tracker::engine {

namespace {

std::optional<std::uint32_t> digit(char character) {
    constexpr std::string_view digits = "0123456789ABCDEF";
    const auto found = digits.find(character);
    return found == std::string_view::npos ? std::nullopt
                                           : std::optional{static_cast<std::uint32_t>(found)};
}

std::uint64_t hash_of(const core::Pattern& pattern, std::uint32_t track) {
    std::uint64_t hash = 0;
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        const auto event = pattern.event_at(track, line);
        const auto bits = std::uint64_t{event.note} | std::uint64_t{event.velocity} << 8U |
                          std::uint64_t{event.module} << 16U |
                          std::uint64_t{event.controller} << 32U |
                          std::uint64_t{event.effect} << 40U | std::uint64_t{event.value} << 48U;
        hash = modules::mix_bits(hash + bits + 0x9E3779B97F4A7C15U);
    }
    return hash;
}

} // namespace

LivePatterns::LivePatterns(const core::Project& project) : project_(&project) {
    const auto changes = [](const core::PatternSlot& slot) {
        const auto* pattern = std::get_if<core::Pattern>(&slot.content);
        return pattern != nullptr &&
               std::any_of(pattern->events.begin(), pattern->events.end(),
                           [](const core::NoteEvent& e) { return changed_by(e.effect); });
    };
    if (std::none_of(project.patterns.begin(), project.patterns.end(), changes)) {
        return;
    }
    patterns_.resize(project.patterns.size());
    std::size_t cells_left = max_cells;
    for (std::size_t slot = 0; slot < patterns_.size(); ++slot) {
        const auto* pattern = std::get_if<core::Pattern>(&project.patterns[slot].content);
        if (pattern == nullptr) {
            continue;
        }
        if (pattern->name.size() == 2) {
            const auto high = digit(pattern->name[0]);
            const auto low = digit(pattern->name[1]);
            if (high && low && !by_name_[*high * 16 + *low]) {
                by_name_[*high * 16 + *low] = slot;
            }
        }
        const std::uint64_t cells = std::uint64_t{pattern->tracks} * pattern->lines;
        if (cells == 0 || cells > cells_left) {
            continue;
        }
        cells_left -= static_cast<std::size_t>(cells);
        auto& live = patterns_[slot];
        live.pattern = pattern;
        live.cells.resize(static_cast<std::size_t>(cells));
        live.tracks.resize(pattern->tracks);
        for (std::uint32_t track = 0; track < pattern->tracks; ++track) {
            live.tracks[track].hash = hash_of(*pattern, track);
        }
    }
}

void LivePatterns::reset() noexcept {
    ++run_;
    budget_ = max_budget;
}

void LivePatterns::add_budget(std::uint32_t cells) noexcept {
    budget_ += std::min(cells, max_budget - budget_);
}

void LivePatterns::continue_from(LivePatterns& earlier) noexcept {
    run_ = earlier.run_;
    budget_ = earlier.budget_;
    for (std::size_t slot = 0; slot < std::min(patterns_.size(), earlier.patterns_.size());
         ++slot) {
        auto& live = patterns_[slot];
        auto& old = earlier.patterns_[slot];
        if (old.changed_run != run_ || live.pattern == nullptr ||
            live.pattern->lines != old.pattern->lines || live.tracks.size() != old.tracks.size()) {
            continue;
        }
        std::swap(live.cells, old.cells);
        live.changed_run = run_;
        for (std::size_t track = 0; track < live.tracks.size(); ++track) {
            if (live.tracks[track].hash == old.tracks[track].hash) {
                live.tracks[track].changed_run = old.tracks[track].changed_run;
            }
        }
    }
}

const LivePatterns::Live* LivePatterns::find(std::size_t slot, std::uint32_t track) const noexcept {
    return slot < patterns_.size() && track < patterns_[slot].tracks.size() ? &patterns_[slot]
                                                                            : nullptr;
}

bool LivePatterns::changed(std::size_t slot, std::uint32_t track) const noexcept {
    const auto* live = find(slot, track);
    return live != nullptr && live->tracks[track].changed_run == run_;
}

core::NoteEvent LivePatterns::event_at(std::size_t slot, std::uint32_t track,
                                       std::uint32_t line) const noexcept {
    if (changed(slot, track)) {
        const auto& live = patterns_[slot];
        const std::size_t lines = live.pattern->lines;
        return line < lines ? live.cells[track * lines + line] : core::NoteEvent{};
    }
    const auto* pattern = slot < project_->patterns.size()
                              ? std::get_if<core::Pattern>(&project_->patterns[slot].content)
                              : nullptr;
    return pattern != nullptr ? pattern->event_at(track, line) : core::NoteEvent{};
}

std::optional<std::size_t> LivePatterns::named(std::uint8_t name) const noexcept {
    return by_name_[name];
}

core::NoteEvent* LivePatterns::open(std::size_t slot, std::uint32_t track,
                                    std::uint32_t cost) noexcept {
    if (find(slot, track) == nullptr) {
        return nullptr;
    }
    auto& live = patterns_[slot];
    const auto lines = live.pattern->lines;
    const bool is_new = live.tracks[track].changed_run != run_;
    const auto total = std::uint64_t{cost} + (is_new ? lines : 0);
    if (total > budget_) {
        return nullptr;
    }
    budget_ -= static_cast<std::uint32_t>(total);
    auto* cells = live.cells.data() + std::size_t{track} * lines;
    if (is_new) {
        for (std::uint32_t line = 0; line < lines; ++line) {
            cells[line] = live.pattern->event_at(track, line);
        }
        live.tracks[track].changed_run = run_;
        live.changed_run = run_;
    }
    return cells;
}

void LivePatterns::set_event(std::size_t slot, std::uint32_t track, std::uint32_t line,
                             const core::NoteEvent& event) noexcept {
    const auto* live = find(slot, track);
    if (live == nullptr || line >= live->pattern->lines || event_at(slot, track, line) == event) {
        return;
    }
    if (auto* cells = open(slot, track, 1)) {
        cells[line] = event;
    }
}

void LivePatterns::rotate(std::size_t slot, std::uint32_t track, std::uint32_t lines) noexcept {
    const auto* live = find(slot, track);
    if (live == nullptr || lines % live->pattern->lines == 0) {
        return;
    }
    const auto count = live->pattern->lines;
    if (auto* cells = open(slot, track, count)) {
        std::rotate(cells, cells + (count - lines % count), cells + count);
    }
}

void LivePatterns::continue_rhythm(std::size_t slot, std::uint32_t track,
                                   std::uint32_t period) noexcept {
    const auto* live = find(slot, track);
    if (live == nullptr || period == 0 || period > live->pattern->lines ||
        live->pattern->lines % period == 0) {
        return;
    }
    const auto count = live->pattern->lines;
    if (auto* cells = open(slot, track, count)) {
        // The part of a period that is missing at the end comes first, taken from the first period.
        // Then the track follows from its start.
        const auto missing = period - count % period;
        std::rotate(cells, cells + (count - missing), cells + count);
        // What was at `line` is now at (line + missing) % count. Going backwards, nothing is
        // overwritten before it is read.
        for (std::uint32_t i = missing; i-- > 0;) {
            cells[i] = cells[(period + i) % count];
        }
    }
}

void LivePatterns::copy_track(std::size_t from, std::size_t to, std::uint32_t track) noexcept {
    const auto* source = find(from, track);
    const auto* target = find(to, track);
    if (from == to || source == nullptr || target == nullptr) {
        return;
    }
    const auto count = std::min(source->pattern->lines, target->pattern->lines);
    if (auto* cells = open(to, track, count)) {
        for (std::uint32_t line = 0; line < count; ++line) {
            cells[line] = event_at(from, track, line);
        }
    }
}

} // namespace tracker::engine
