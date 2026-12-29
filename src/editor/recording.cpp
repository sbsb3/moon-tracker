#include "editor/recording.h"

#include "core/edit.h"

#include <algorithm>
#include <limits>
#include <map>
#include <utility>
#include <vector>

namespace tracker::editor {

namespace {

using engine::Performed;

/// Times are counted in the steps of the delay effects 40 to 5F.
constexpr std::int64_t steps = 32;
constexpr std::uint8_t first_delay = 0x40;
constexpr std::int64_t nobody = std::numeric_limits<std::int64_t>::min();

struct Note {
    std::int64_t start = 0;
    std::int64_t end = 0;
    const Performed* event = nullptr;
};

struct Change {
    std::int64_t time = 0;
    std::uint16_t value = 0;
};

/// An event that has its place, but for the first line of the pattern.
struct Placed {
    std::size_t track = 0;
    std::int64_t time = 0;
    core::NoteEvent event;
};

struct Timing {
    bool quantize = false;
    std::int64_t ticks = 0; ///< In a line, if delays only last whole ticks. Otherwise 0.
};

std::int64_t time_of(const engine::SongPosition& position, const Timing& timing) {
    constexpr std::int64_t parts = engine::SongPosition::parts;
    if (timing.quantize) {
        return (position.line + (position.part >= parts / 2 ? 1 : 0)) * steps;
    }
    if (timing.ticks > 0) {
        // The first step that is rounded down to the nearest tick.
        const auto tick = (position.part * timing.ticks + parts / 2) / parts;
        return position.line * steps + (tick * steps + timing.ticks - 1) / timing.ticks;
    }
    return position.line * steps + (position.part * steps + parts / 2) / parts;
}

bool in_range(const Performed& event) {
    return event.position.line >= 0 && event.position.line <= core::EditLimits::position;
}

std::vector<Note> find_notes(std::span<const Performed> events, std::int64_t end,
                             const Timing& timing) {
    std::vector<Note> notes;
    std::map<modules::NoteId, std::size_t> held;
    for (const auto& event : events) {
        const auto time = time_of(event.position, timing);
        if (event.type == Performed::Type::note_on &&
            event.number < core::NoteEvent::note_off - 1) {
            held.insert_or_assign(event.note, notes.size());
            notes.push_back({time, end * steps, &event});
        } else if (event.type == Performed::Type::note_off) {
            if (const auto found = held.find(event.note); found != held.end()) {
                notes[found->second].end = time;
                held.erase(found);
            }
        }
    }
    for (auto& note : notes) {
        // A track has a single cell on each line, which holds the start.
        note.end = std::max(note.end, (note.start / steps + 1) * steps);
    }
    std::ranges::stable_sort(notes, {}, &Note::start);
    return notes;
}

/// Changes of each controller, in the order in which they were first used.
std::vector<std::pair<const Performed*, std::vector<Change>>>
find_changes(std::span<const Performed> events, std::int32_t ticks_per_line, const Timing& timing) {
    std::vector<std::pair<const Performed*, std::vector<Change>>> result;
    std::map<std::pair<std::uint32_t, std::uint8_t>, std::size_t> known;
    const std::int64_t ticks =
        timing.quantize ? 1 : std::clamp<std::int64_t>(ticks_per_line, 1, steps);
    for (const auto& event : events) {
        if (event.type != Performed::Type::controller || event.number == 0) {
            continue;
        }
        const auto [found, added] = known.try_emplace({event.module, event.number}, result.size());
        if (added) {
            result.emplace_back(&event, std::vector<Change>{});
        }
        auto& changes = result[found->second].second;
        const Change change{time_of(event.position, timing), event.value};
        if (!changes.empty() &&
            changes.back().time * ticks / steps == change.time * ticks / steps) {
            changes.back() = change;
        } else {
            changes.push_back(change);
        }
    }
    return result;
}

/// The first row from `y` on where nothing is between two lines.
std::int32_t free_row(const core::Project& project, std::int32_t y, std::int64_t first,
                      std::int64_t last) {
    constexpr auto height = core::PatternSlot::supertrack_height;
    const auto row_of = [&](const core::PatternSlot& slot) {
        return project.has_supertracks() ? slot.supertrack() : slot.row();
    };
    std::vector<std::int32_t> used;
    for (std::size_t i = 0; i < project.patterns.size(); ++i) {
        const auto* pattern = project.pattern_for_slot(i);
        const auto& slot = project.patterns[i];
        if (pattern != nullptr && slot.x < last && std::int64_t{slot.x} + pattern->lines > first) {
            used.push_back(row_of(slot));
        }
    }
    std::ranges::sort(used);
    core::PatternSlot wanted;
    wanted.y = y;
    auto row = row_of(wanted);
    for (const auto other : used) {
        row += other == row ? 1 : 0;
    }
    return static_cast<std::int32_t>(
        std::min<std::int64_t>(std::int64_t{row} * height, core::EditLimits::position));
}

} // namespace

std::uint8_t pattern_velocity(std::int32_t velocity) noexcept {
    return velocity >= modules::max_velocity
               ? std::uint8_t{0}
               : static_cast<std::uint8_t>(std::max(velocity, 0) / 2 + 1);
}

Recorded add_recording(core::Project& project, std::span<const Performed> performed,
                       std::int64_t end, std::int32_t ticks_per_line, std::int32_t y,
                       const RecordOptions& options, std::uint32_t icon_seed) {
    std::vector<Performed> events;
    for (const auto& event : performed) {
        // The module may have been deleted since.
        if (in_range(event) && project.has_module(event.module)) {
            events.push_back(event);
        }
    }
    Recorded result;
    std::vector<Placed> placed;

    std::vector<std::int64_t> ends; // Of the last note on each track.
    // More ticks than steps can't be told apart.
    const std::int64_t ticks =
        project.whole_tick_delays ? std::clamp<std::int64_t>(ticks_per_line, 1, steps) : 0;
    const auto notes = find_notes(events, end, {options.quantize_notes, ticks});
    for (const auto& note : notes) {
        // On the line where one ends, the next one can only begin at the same time: it takes the
        // cell, because a new note ends the one before.
        const auto free = std::ranges::find_if(ends, [&](std::int64_t earlier) {
            return note.start == earlier || note.start / steps > earlier / steps;
        });
        const auto track = static_cast<std::size_t>(free - ends.begin());
        if (free == ends.end()) {
            ends.push_back(note.end);
        } else {
            *free = note.end;
        }
        core::NoteEvent event;
        event.note = static_cast<std::uint8_t>(note.event->number + 1);
        if (note.event->bend != 0) { // Between two keys.
            event.note = core::NoteEvent::set_pitch;
            event.value = static_cast<std::uint16_t>(
                std::clamp(modules::pitch_base - note.event->number * 256 - note.event->bend, 0,
                           modules::pitch_base));
        }
        event.velocity = pattern_velocity(note.event->value);
        event.module = static_cast<std::uint16_t>(note.event->module + 1);
        placed.push_back({track, note.start, event});
        placed.push_back({track, note.end, {.note = core::NoteEvent::note_off}});
    }

    std::size_t tracks = ends.size();
    const auto changes =
        find_changes(events, ticks_per_line, {options.quantize_controllers, ticks});
    for (const auto& [event, list] : changes) {
        // As many tracks as there are changes on one line.
        std::size_t used = 0;
        std::size_t track = 0;
        std::int64_t line = nobody;
        for (const auto& change : list) {
            track = change.time / steps == line ? track + 1 : 0;
            line = change.time / steps;
            used = std::max(used, track + 1);
            placed.push_back({tracks + track,
                              change.time,
                              {.module = static_cast<std::uint16_t>(event->module + 1),
                               .controller = event->number,
                               .value = change.value}});
        }
        tracks += used;
    }
    if (placed.empty()) {
        return result;
    }

    const auto [earliest, latest] = std::ranges::minmax(placed, {}, &Placed::time);
    auto first = earliest.time / steps;
    auto lines = latest.time / steps + 1 - first;
    if (options.fit_to_grid) {
        const auto grid = std::max<std::int64_t>(options.grid_lines, 1);
        lines += first % grid;
        first -= first % grid;
        lines = (lines + grid - 1) / grid * grid;
    }
    lines = std::min<std::int64_t>(lines, core::EditLimits::lines);
    // make_pattern() would rather leave out lines.
    tracks = std::min(tracks, static_cast<std::size_t>(core::EditLimits::cells / lines));
    auto pattern =
        core::make_pattern(static_cast<std::uint32_t>(tracks), static_cast<std::uint32_t>(lines));
    pattern.icon = core::make_icon(icon_seed);
    for (const auto& [track, time, event] : placed) {
        const auto line = time / steps - first;
        auto* const cell = track < tracks && line < lines
                               ? core::cell(pattern, static_cast<std::uint32_t>(track),
                                            static_cast<std::uint32_t>(line))
                               : nullptr;
        const bool ends_note = event.note == core::NoteEvent::note_off;
        if (cell == nullptr) {
            result.left_out += ends_note ? 0 : 1;
            continue;
        }
        *cell = event;
        const auto delay = time % steps;
        cell->effect =
            delay == 0 ? std::uint8_t{0} : static_cast<std::uint8_t>(first_delay + delay);
        if (!ends_note) {
            ++(event.controller != 0 ? result.changes : result.notes);
        }
    }
    result.slot = core::add_pattern(project, std::move(pattern), static_cast<std::int32_t>(first),
                                    free_row(project, y, first, first + lines));
    return result;
}

} // namespace tracker::editor
