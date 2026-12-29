// Pattern playback ported from the SunVox 1.3b engine, sunvox_engine.cpp.
// Copyright (C) 2002 - 2008 Alex Zolotov <nightradio@gmail.com>
// BSD-3-Clause; see THIRD_PARTY_NOTICES.md for the notice and PROVENANCE.md for the changes.
//
// The archive handles effects 01 to 03, 08 to 0A and 0F. The others are written from the
// description in the manual. Where the archive and SunVox 2.1.4d differ, this follows the latter:
// see docs/pattern-effects.md.

#include "engine/sequencer.h"

#include "modules/sine_table.h"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <map>
#include <tuple>
#include <utility>

namespace tracker::engine {

namespace {

using modules::Event;
using modules::EventType;

enum Effect : std::uint8_t {
    slide_up = 0x01,
    slide_down = 0x02,
    slide_to_note = 0x03,
    vibrato = 0x04,
    bend_up = 0x05,
    bend_down = 0x06,
    relative_offset = 0x07,
    arpeggio = 0x08,
    sample_offset = 0x09,
    velocity_slide = 0x0A,
    tempo = 0x0F,
    fine_slide_up = 0x11,
    fine_slide_down = 0x12,
    set_flags = 0x13,
    reset_flags = 0x14,
    tune = 0x15,
    retrigger = 0x19,
    fine_velocity_slide = 0x1A,
    cut = 0x1C,
    delay = 0x1D,
    set_bpm = 0x1F,
    probability = 0x20,
    probability_and_velocity = 0x21,
    random_value = 0x22,
    random_value_between = 0x23,
    note_from_line = 0x24,
    note_from_lines = 0x25,
    note_from_track = 0x26,
    note_from_tracks = 0x27,
    note_from_first_track = 0x28,
    note_from_lines_of_first_track = 0x29,
    stop_song = 0x30,
    jump = 0x31,
    set_jump_mode = 0x32,
    set_options = 0x34,
    bind_midi = 0x35,
    delete_cell = 0x38,
    rotate_track = 0x39,
    continue_rhythm = 0x3A,
    copy_to_pattern = 0x3B,
    copy_from_pattern = 0x3C,
    write_random = 0x3D,
    first_line_delay = 0x40,
    last_line_delay = 0x5F, ///< 31/32 of a line.
};

/// Modes of set_jump_mode.
enum JumpMode : std::uint8_t {
    from_song_start,
    from_pattern_start,
    before_pattern_start,
    from_next_line,
    before_next_line,
    jump_modes,
};

/// Bits of set_options. The others concern things that we don't have.
enum Option : std::uint8_t {
    no_slide_on_first_tick = 1,
    no_velocity_slide_on_first_tick = 2,
    short_midi_values = 8,
};

/// Parts of a cell that write_random can set.
enum Column : std::uint8_t {
    note_column,
    velocity_column,
    module_column,
    controller_column,
    effect_column,
    high_value_column,
    low_value_column,
    value_column,
};

constexpr std::int32_t semitone = 256;
constexpr std::int32_t slide_unit = 4; ///< Slides use 64 units per semitone.
constexpr std::int32_t lowest_pitch = 2 * modules::pitch_base; ///< Below what modules play.
constexpr std::uint32_t vibrato_cycle = 0x10000;
constexpr std::int32_t max_tuning = 128 * semitone;
constexpr std::int32_t tuning_center = 128; ///< Of both parameters of the tuning effect.
constexpr std::int32_t note_c5 = 61;        ///< Leaves a note taken from elsewhere as it is.
constexpr std::int32_t last_note = core::NoteEvent::note_off - 1;
constexpr std::uint32_t automation_max = modules::automation_max;

constexpr std::int32_t max_bpm = 65535;
constexpr std::int32_t max_ticks_per_line = 255;
constexpr std::int32_t first_bpm_value = 32; ///< Smaller tempo values set the ticks per line.

std::int32_t clamp_bpm(std::int32_t bpm) { return std::clamp(bpm, 1, max_bpm); }
std::int32_t clamp_ticks(std::int32_t ticks) { return std::clamp(ticks, 1, max_ticks_per_line); }

/// Values of the tempo effect that set the grid that an editor shows.
bool is_time_grid(std::uint16_t value) {
    return (value >= 0xF001 && value <= 0xF020) || (value >= 0xF100 && value <= 0xF120);
}

/// Applies a tempo effect to whichever value it sets.
void apply_tempo(std::uint16_t value, std::int32_t& bpm, std::int32_t& ticks_per_line) {
    if (is_time_grid(value)) {
        return;
    }
    if (value < first_bpm_value) {
        ticks_per_line = clamp_ticks(value);
    } else {
        bpm = clamp_bpm(value);
    }
}

bool is_note(std::uint8_t note) { return note > 0 && note < core::NoteEvent::note_off; }

/// Whether a cell gives a pitch, as a note or as a value.
bool has_pitch(const core::NoteEvent& event) {
    return is_note(event.note) || event.note == core::NoteEvent::set_pitch;
}

/// The note that is nearest to a pitch from a pattern, for modules that go by keys.
std::uint8_t nearest_note(std::uint16_t pitch) {
    const auto key = (modules::pitch_base - pitch + semitone / 2) / semitone;
    return static_cast<std::uint8_t>(std::clamp(key + 1, 1, last_note));
}

bool is_delayed(const core::NoteEvent& event) {
    return (event.effect == delay && event.value != 0) ||
           (event.effect > first_line_delay && event.effect <= last_line_delay);
}

std::uint32_t high_byte(std::uint16_t value) { return value >> 8U; }
std::uint32_t low_byte(std::uint16_t value) { return value & 0xFFU; }

/// Per tick. Upwards is positive.
std::int32_t velocity_change(std::uint16_t value) {
    return low_byte(value) != 0 ? -static_cast<std::int32_t>(low_byte(value))
                                : static_cast<std::int32_t>(high_byte(value));
}

/// Once per line. Unlike in a slide per tick, both directions count.
std::int32_t fine_velocity_change(std::uint16_t value) {
    return static_cast<std::int32_t>(high_byte(value)) - static_cast<std::int32_t>(low_byte(value));
}

std::int32_t limit_pitch(std::int32_t pitch) {
    return std::clamp(pitch, -modules::pitch_base, lowest_pitch);
}

/// What a vibrato adds to the pitch value: it goes down first. 0x40 is a semitone.
std::int32_t vibrato_offset(std::uint32_t phase, std::uint32_t depth) {
    const std::int32_t height = modules::half_sine[phase >> 7U & 0xFFU];
    const std::int32_t value = phase < vibrato_cycle / 2 ? height : -height;
    // Rounded as SunVox does, to 1/128 semitone.
    return ((value * static_cast<std::int32_t>(depth) + 64) >> 7) * 2;
}

/// The flags of effects 13 and 14, which have a hexadecimal digit each.
std::uint32_t module_flags(std::uint16_t value) {
    return ((value & 0x00FU) != 0 ? core::Module::flag_mute : 0U) |
           ((value & 0x0F0U) != 0 ? core::Module::flag_solo : 0U) |
           ((value & 0xF00U) != 0 ? core::Module::flag_bypass : 0U);
}

} // namespace

std::uint32_t tick_length(std::uint32_t sample_rate, std::int32_t bpm) noexcept {
    // Two divisions, so that the rounding matches the original.
    const std::uint64_t length =
        (std::uint64_t{sample_rate} * 60 << 8U) / static_cast<std::uint32_t>(clamp_bpm(bpm)) / 24;
    return static_cast<std::uint32_t>(
        std::clamp<std::uint64_t>(length, 256, std::numeric_limits<std::uint32_t>::max()));
}

bool Sequencer::Flow::changed_by(std::uint8_t effect) noexcept {
    return effect == tempo || effect == set_bpm || effect == stop_song || effect == engine::jump ||
           effect == set_jump_mode;
}

void Sequencer::Flow::apply(std::uint8_t effect, std::uint16_t value, std::int64_t line,
                            std::int64_t start) noexcept {
    switch (effect) {
    case tempo:
        apply_tempo(value, bpm, ticks_per_line);
        break;
    case set_bpm:
        bpm = clamp_bpm(value);
        break;
    case stop_song:
        stop = true;
        break;
    case engine::jump:
        switch (jump_mode) {
        case from_pattern_start:
            jump = start + value;
            break;
        case before_pattern_start:
            jump = start - value;
            break;
        case from_next_line:
            jump = line + 1 + value;
            break;
        case before_next_line:
            jump = line + 1 - value;
            break;
        default:
            jump = value;
            break;
        }
        jump = std::max<std::int64_t>(*jump, 0);
        break;
    case set_jump_mode:
        if (low_byte(value) < jump_modes) {
            jump_mode = static_cast<std::uint8_t>(low_byte(value));
        }
        break;
    default:
        break;
    }
}

Sequencer::Sequencer(std::shared_ptr<const core::Project> project, std::uint32_t seed)
    : project_(std::move(project)), live_(*project_), random_(seed) {
    shares_tracks_ = project_->has_supertracks();
    const bool any_solo = project_->has_solo_pattern();
    for (std::size_t slot = 0; slot < project_->patterns.size(); ++slot) {
        const auto* pattern = project_->pattern_for_slot(slot);
        const std::int64_t start = project_->patterns[slot].x;
        if (!pattern || pattern->lines == 0) {
            continue;
        }
        // Muted patterns count for the length of the song. The silent ones can still play alone.
        const auto end = start + pattern->lines;
        song_lines_ = std::max(song_lines_, end);
        const bool silent = end <= 0 || !project_->patterns[slot].heard(any_solo);
        const auto* clone = std::get_if<core::PatternClone>(&project_->patterns[slot].content);
        const auto source = clone != nullptr ? static_cast<std::size_t>(clone->source) : slot;
        entries_.push_back({.pattern = pattern,
                            .start = start,
                            .end = end,
                            .slot = slot,
                            .source = source,
                            .silent = silent});
    }
    if (project_->restart_line > 0 && project_->restart_line < song_lines_) {
        restart_line_ = project_->restart_line;
    }
    place_tracks();
    std::stable_sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) {
        return a.start != b.start ? a.start < b.start : a.end < b.end;
    });

    entry_of_slot_.assign(project_->patterns.size(), no_entry);
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        entry_of_slot_[entries_[i].slot] = i;
    }

    // The largest number of patterns that play at once.
    std::vector<std::int64_t> ends;
    for (const auto& entry : entries_) {
        if (!entry.silent) {
            ends.push_back(entry.end);
        }
    }
    std::sort(ends.begin(), ends.end());
    std::size_t rows = entries_.empty() ? 0 : 1; // For a pattern that plays alone.
    std::size_t begun = 0;
    std::size_t ended = 0;
    for (const auto& entry : entries_) {
        if (entry.silent) {
            continue;
        }
        while (ends[ended] <= entry.start) {
            ++ended;
        }
        const std::size_t count = ++begun - ended;
        if (count > max_playing_patterns) {
            ++dropped_patterns_;
        }
        rows = std::max(rows, std::min(count, max_playing_patterns));
    }

    effects_.resize((shares_tracks_ ? supertracks_.size() : rows) * tracks_per_row_);
    delayed_.resize(rows * tracks_per_row_);
    began_note_.resize(rows * tracks_per_row_);
    row_used_.resize(rows);
    playing_patterns_.reserve(rows);
    for (const auto& module : project_->modules) {
        tuning_.push_back(module ? Tuning{module->finetune, module->relative_note} : Tuning{});
    }
    start_bpm_ = clamp_bpm(project_->bpm);
    start_ticks_ = clamp_ticks(project_->ticks_per_line);
    flow_ = initial_flow();
}

void Sequencer::place_tracks() {
    std::map<std::int32_t, std::size_t> index_of_row;
    std::size_t track_count = 0;
    std::vector<Entry> kept;
    for (auto entry : entries_) {
        const auto tracks = entry.pattern->tracks;
        std::uint32_t added = tracks;
        if (shares_tracks_) {
            const auto row = project_->patterns[entry.slot].supertrack();
            const auto found = index_of_row.find(row);
            const bool is_new = found == index_of_row.end();
            entry.supertrack = is_new ? supertracks_.size() : found->second;
            const std::uint32_t before = is_new ? 0 : supertracks_[entry.supertrack].tracks;
            added = std::max(tracks, before) - before;
            if (added > max_total_tracks - track_count) {
                ++dropped_patterns_;
                continue;
            }
            if (is_new) {
                index_of_row.emplace(row, entry.supertrack);
                supertracks_.push_back({.row = row});
            }
            supertracks_[entry.supertrack].tracks += added;
        } else if (added > max_total_tracks - track_count) {
            ++dropped_patterns_;
            continue;
        }
        entry.first_track = track_count;
        track_count += added;
        tracks_per_row_ = std::max<std::size_t>(tracks_per_row_, tracks);
        kept.push_back(entry);
    }
    entries_ = std::move(kept);

    tracks_.resize(track_count);
    const auto set_lanes = [&](std::size_t first, std::uint32_t count, std::uint64_t owner) {
        for (std::size_t t = 0; t < count; ++t) {
            tracks_[first + t].lane = owner << 32U | t;
        }
    };
    std::size_t first = 0;
    for (auto& supertrack : supertracks_) {
        supertrack.first_track = first;
        first += supertrack.tracks;
        // No lane may depend on which other rows are in use.
        set_lanes(supertrack.first_track, supertrack.tracks,
                  static_cast<std::uint64_t>(supertrack.row));
    }
    for (auto& entry : entries_) {
        if (shares_tracks_) {
            entry.first_track = supertracks_[entry.supertrack].first_track;
        } else {
            set_lanes(entry.first_track, entry.pattern->tracks, entry.slot);
        }
    }
}

template <typename Function> void Sequencer::for_each_track(Function function) noexcept {
    const auto visit = [&](std::size_t first_track, std::size_t count, std::size_t row) {
        for (std::size_t t = 0; t < count; ++t) {
            function(tracks_[first_track + t], effects_[row * tracks_per_row_ + t]);
        }
    };
    if (!shares_tracks_) {
        for (const auto& playing : playing_patterns_) {
            const auto& entry = entries_[playing.entry];
            visit(entry.first_track, entry.pattern->tracks, playing.effects);
        }
        return;
    }
    for (std::size_t i = 0; i < supertracks_.size(); ++i) {
        if (supertracks_[i].active) {
            visit(supertracks_[i].first_track, supertracks_[i].tracks, i);
        }
    }
}

void Sequencer::find_active_supertracks() noexcept {
    for (auto& supertrack : supertracks_) {
        if (supertrack.active) {
            const auto first =
                tracks_.begin() + static_cast<std::ptrdiff_t>(supertrack.first_track);
            supertrack.active = std::any_of(first, first + supertrack.tracks,
                                            [](const Track& t) { return t.held; });
        }
    }
    if (shares_tracks_) {
        for (const auto& playing : playing_patterns_) {
            supertracks_[entries_[playing.entry].supertrack].active = true;
        }
    }
}

Sequencer::Flow Sequencer::initial_flow() const noexcept {
    Flow flow;
    flow.bpm = start_bpm_;
    flow.ticks_per_line = start_ticks_;
    return flow;
}

void Sequencer::change_bpm(std::int32_t bpm) noexcept {
    start_bpm_ = clamp_bpm(bpm);
    flow_.bpm = start_bpm_;
}

void Sequencer::change_ticks_per_line(std::int32_t ticks) noexcept {
    start_ticks_ = clamp_ticks(ticks);
    flow_.ticks_per_line = start_ticks_;
    find_next_delay();
}

void Sequencer::restart(std::int64_t line) noexcept {
    const auto before = flow_;
    start(line);
    flow_.bpm = before.bpm;
    flow_.ticks_per_line = before.ticks_per_line;
    tick_ = ticks_per_line() - 1;
}

void Sequencer::jump_now(std::int64_t line) noexcept {
    flow_.jump = line;
    tick_ = std::max(tick_, ticks_per_line() - 1);
}

void Sequencer::start(std::int64_t line) noexcept {
    constexpr std::int64_t last_line = std::numeric_limits<std::int32_t>::max();
    if (song_lines_ > 0 || endless_) {
        alone_.reset();
        begin_at(std::clamp<std::int64_t>(line, 0, endless_ ? last_line : song_lines_ - 1));
    }
}

void Sequencer::start_pattern(std::size_t slot) noexcept {
    if (const auto index = entry_of_slot(slot); index != no_entry) {
        alone_ = slot;
        next_alone_ = slot;
        begin_at(entries_[index].start);
    }
}

void Sequencer::begin_at(std::int64_t line) noexcept {
    flow_ = initial_flow();
    options_ = 0;
    ignores_jumps_ = false;
    live_.reset();
    rewind(line);
    --line_;
    tick_ = ticks_per_line() - 1;
    playing_ = true;
}

bool Sequencer::short_midi_controllers() const noexcept {
    return (options_ & short_midi_values) != 0;
}

std::int64_t Sequencer::first_line() const noexcept {
    const auto index = alone_ ? entry_of_slot(*alone_) : no_entry;
    return index == no_entry ? 0 : entries_[index].start;
}

std::optional<std::int64_t> Sequencer::line_after(std::int64_t lines) const noexcept {
    if (endless_ || lines < song_lines_) {
        return lines;
    }
    if (!loop_ || song_lines_ == 0) {
        return std::nullopt;
    }
    return restart_line_ + (lines - song_lines_) % (song_lines_ - restart_line_);
}

bool Sequencer::advance_alone(std::optional<std::int64_t> jump, SequencerSink& sink) noexcept {
    const auto next = jump.value_or(line_ + 1);
    if (const auto index = entry_of_slot(*alone_);
        index != no_entry && plays_at(entries_[index], next)) {
        if (jump) {
            jump_to(next, sink);
        } else {
            line_ = next;
        }
        return true;
    }
    // It has ended, also by a jump out of it, or an edit has removed it.
    release_all(sink);
    if (entry_of_slot(next_alone_) != no_entry) {
        alone_ = next_alone_;
    }
    const auto index = entry_of_slot(*alone_);
    if (index == no_entry) {
        return false;
    }
    rewind(entries_[index].start);
    return true;
}

void Sequencer::tick(SequencerSink& sink) noexcept {
    if (!playing_) {
        return;
    }
    if (live_.active()) {
        // By time, so that a fast tempo doesn't mean more work in each second.
        constexpr std::uint32_t cells_per_minute = std::uint32_t{1} << 23U; // Per 1/24 beat.
        live_.add_budget(cells_per_minute / static_cast<std::uint32_t>(flow_.bpm));
    }
    if (++tick_ >= ticks_per_line()) {
        tick_ = 0;
        const auto jump = std::exchange(flow_.jump, std::nullopt);
        if (alone_) {
            if (!advance_alone(jump, sink)) {
                finish(sink);
                return;
            }
        } else if (!jump || endless_) {
            ++line_;
        } else if (*jump < song_lines_) {
            jump_to(*jump, sink);
        } else {
            line_ = song_lines_;
        }
        if (!alone_ && !endless_ && line_ >= song_lines_) {
            if (!loop_) {
                finish(sink);
                return;
            }
            release_all(sink);
            rewind(restart_line_);
        }
        select_patterns(sink);
        play_line(sink);
        if (flow_.stop) {
            finish(sink);
            return;
        }
    }
    play_due(0, sink);
    for_each_track([&](Track& track, Effects& effects) { continue_effects(track, effects, sink); });
}

void Sequencer::finish(SequencerSink& sink) noexcept {
    release_all(sink);
    if (ends_other_notes_) {
        sink.send_to_all({.type = EventType::all_notes_off});
    }
    playing_patterns_.clear();
    playing_ = false;
}

void Sequencer::stop(SequencerSink& sink) noexcept {
    if (playing_) {
        release_all(sink);
        playing_patterns_.clear();
        playing_ = false;
    }
}

void Sequencer::continue_from(Sequencer& earlier, SequencerSink& sink) noexcept {
    playing_ = earlier.playing_;
    loop_ = earlier.loop_;
    endless_ = earlier.endless_;
    line_ = earlier.line_;
    tick_ = earlier.tick_;
    last_note_ = earlier.last_note_;
    random_ = earlier.random_;
    options_ = earlier.options_;
    waiting_ = earlier.waiting_;
    live_.continue_from(earlier.live_);
    // The tempo and tuning may come from an effect, so they stay unless the edit changed them.
    flow_ = earlier.flow_;
    if (project_->bpm != earlier.project_->bpm) {
        flow_.bpm = clamp_bpm(project_->bpm);
    }
    if (project_->ticks_per_line != earlier.project_->ticks_per_line) {
        flow_.ticks_per_line = clamp_ticks(project_->ticks_per_line);
    }
    alone_ = earlier.alone_;
    next_alone_ = earlier.next_alone_;
    if (alone_) {
        const auto index = entry_of_slot(*alone_);
        const auto before = earlier.entry_of_slot(*alone_);
        if (index != no_entry && before != no_entry) { // It goes on, wherever it has been moved.
            const auto distance = entries_[index].start - earlier.entries_[before].start;
            line_ += distance;
            if (flow_.jump) {
                *flow_.jump += distance;
            }
        }
    }
    for (std::size_t i = 0; i < std::min(tuning_.size(), earlier.tuning_.size()); ++i) {
        const auto& module = project_->modules[i];
        const auto& before = earlier.project_->modules[i];
        if (!module || !before || module->type != before->type) {
            continue;
        }
        if (module->finetune == before->finetune) {
            tuning_[i].finetune = earlier.tuning_[i].finetune;
        }
        if (module->relative_note == before->relative_note) {
            tuning_[i].relative_note = earlier.tuning_[i].relative_note;
        }
    }

    if (shares_tracks_ != earlier.shares_tracks_) {
        // The tracks have another meaning now. Patterns go on, but with new notes.
        earlier.release_all(sink);
        earlier.playing_patterns_.clear();
    }
    const bool own_tracks = !shares_tracks_ && !earlier.shares_tracks_;
    for (const auto& entry : entries_) {
        const auto index = earlier.entry_of_slot(entry.slot);
        if (index == no_entry || !own_tracks) {
            continue;
        }
        const auto& old = earlier.entries_[index];
        std::copy_n(earlier.tracks_.begin() + static_cast<std::ptrdiff_t>(old.first_track),
                    std::min(entry.pattern->tracks, old.pattern->tracks),
                    tracks_.begin() + static_cast<std::ptrdiff_t>(entry.first_track));
    }

    const std::size_t kept_tracks = std::min(tracks_per_row_, earlier.tracks_per_row_);
    const auto copy_row = [&](std::size_t from, std::size_t to) {
        const auto source = static_cast<std::ptrdiff_t>(from * earlier.tracks_per_row_);
        const auto target = static_cast<std::ptrdiff_t>(to * tracks_per_row_);
        std::copy_n(earlier.delayed_.begin() + source, kept_tracks, delayed_.begin() + target);
        std::copy_n(earlier.began_note_.begin() + source, kept_tracks,
                    began_note_.begin() + target);
        if (own_tracks) {
            std::copy_n(earlier.effects_.begin() + source, kept_tracks, effects_.begin() + target);
        }
    };
    // Unused rows count too, because patterns inherit their contents.
    for (std::size_t row = 0; row < std::min(row_used_.size(), earlier.row_used_.size()); ++row) {
        copy_row(row, row);
    }
    if (shares_tracks_ && earlier.shares_tracks_) {
        copy_supertracks(earlier, sink);
    }
    if (!playing_) {
        return;
    }

    const auto active = [&](std::size_t entry) {
        return entry != no_entry && plays_at(entries_[entry], line_);
    };
    // Patterns that go on keep their row where it still exists. The others get a free one.
    for (const auto& playing : earlier.playing_patterns_) {
        if (playing.row < row_used_.size() &&
            active(entry_of_slot(earlier.entries_[playing.entry].slot))) {
            row_used_[playing.row] = 1;
        }
    }
    // What was left of the line in the other rows belongs to patterns that are gone.
    for (std::size_t row = 0; row < row_used_.size(); ++row) {
        if (row_used_[row] == 0) {
            for (std::size_t t = 0; t < tracks_per_row_; ++t) {
                delayed_[row * tracks_per_row_ + t] = {};
                began_note_[row * tracks_per_row_ + t] = 0;
                if (!shares_tracks_) {
                    effects_[row * tracks_per_row_ + t].line = {};
                }
            }
        }
    }
    for (; next_entry_ < entries_.size() && entries_[next_entry_].start <= line_; ++next_entry_) {
        if (!active(next_entry_)) {
            continue;
        }
        const auto before =
            std::find_if(earlier.playing_patterns_.begin(), earlier.playing_patterns_.end(),
                         [&](const Playing& p) {
                             return earlier.entries_[p.entry].slot == entries_[next_entry_].slot;
                         });
        const bool goes_on = before != earlier.playing_patterns_.end();
        if (goes_on && before->row < row_used_.size()) {
            playing_patterns_.push_back(playing_at(next_entry_, before->row));
            continue;
        }
        const auto free = std::find(row_used_.begin(), row_used_.end(), std::uint8_t{0});
        if (free == row_used_.end()) {
            continue; // Counted in dropped_patterns_.
        }
        *free = 1;
        const auto row = static_cast<std::size_t>(free - row_used_.begin());
        playing_patterns_.push_back(playing_at(next_entry_, row));
        if (goes_on) {
            copy_row(before->row, row);
        } else {
            begin_pattern(playing_patterns_.back());
        }
    }

    if (shares_tracks_) {
        release_orphans(sink);
        find_next_delay();
        return;
    }
    // Release what no longer has a track that could do it.
    for (const auto& playing : earlier.playing_patterns_) {
        const auto& old = earlier.entries_[playing.entry];
        const auto index = entry_of_slot(old.slot);
        const bool goes_on = std::any_of(playing_patterns_.begin(), playing_patterns_.end(),
                                         [&](const Playing& p) { return p.entry == index; });
        std::uint32_t kept = 0;
        if (index != no_entry) {
            const auto& entry = entries_[index];
            const auto carried = std::min(entry.pattern->tracks, old.pattern->tracks);
            if (goes_on) {
                kept = carried;
            } else {
                for (std::uint32_t t = 0; t < carried; ++t) {
                    tracks_[entry.first_track + t].held = false;
                }
            }
        }
        for (std::uint32_t t = kept; t < old.pattern->tracks; ++t) {
            release(earlier.tracks_[old.first_track + t], sink);
        }
    }
    find_next_delay();
}

void Sequencer::copy_supertracks(Sequencer& earlier, SequencerSink& sink) noexcept {
    for (std::size_t i = 0; i < earlier.supertracks_.size(); ++i) {
        const auto& old = earlier.supertracks_[i];
        const auto found = std::find_if(supertracks_.begin(), supertracks_.end(),
                                        [&](const Supertrack& s) { return s.row == old.row; });
        std::uint32_t kept = 0;
        if (found != supertracks_.end()) {
            kept = std::min(found->tracks, old.tracks);
            found->active = old.active;
            const auto to = static_cast<std::size_t>(found - supertracks_.begin());
            for (std::size_t t = 0; t < kept; ++t) {
                tracks_[found->first_track + t] = earlier.tracks_[old.first_track + t];
                effects_[to * tracks_per_row_ + t] =
                    earlier.effects_[i * earlier.tracks_per_row_ + t];
            }
        }
        for (std::size_t t = kept; t < old.tracks; ++t) {
            release(earlier.tracks_[old.first_track + t], sink);
        }
    }
}

void Sequencer::release_orphans(SequencerSink& sink) noexcept {
    for (std::size_t i = 0; i < supertracks_.size(); ++i) {
        const auto& supertrack = supertracks_[i];
        for (std::size_t t = 0; t < supertrack.tracks; ++t) {
            auto& track = tracks_[supertrack.first_track + t];
            const auto index = track.held ? entry_of_slot(track.slot) : no_entry;
            const bool stays = index != no_entry && entries_[index].supertrack == i &&
                               t < entries_[index].pattern->tracks && heard(entries_[index]) &&
                               (keeps_notes(entries_[index]) ||
                                (entries_[index].start <= line_ && line_ < entries_[index].end));
            if (!stays) {
                release(track, sink);
            }
        }
    }
    for (const auto& playing : playing_patterns_) {
        supertracks_[entries_[playing.entry].supertrack].active = true;
    }
}

void Sequencer::rewind(std::int64_t line) noexcept {
    line_ = line;
    next_delay_ = tick_parts;
    waiting_ = false;
    next_entry_ = 0;
    playing_patterns_.clear();
    std::fill(row_used_.begin(), row_used_.end(), std::uint8_t{0});
    for (auto& effects : effects_) {
        effects.sliding = false;
        effects.has_arpeggio = false;
        effects.velocity_slide = 0;
        effects.line = {};
        effects.forget();
    }
    std::fill(delayed_.begin(), delayed_.end(), Delayed{});
    std::fill(began_note_.begin(), began_note_.end(), std::uint8_t{0});
    for (auto& supertrack : supertracks_) {
        supertrack.active = false;
    }
    if (shares_tracks_) {
        for (auto& track : tracks_) {
            track.detach();
        }
    }
}

void Sequencer::jump_to(std::int64_t line, SequencerSink& sink) noexcept {
    if (line == line_ + 1) {
        ++line_;
        return;
    }
    // Every pattern begins anew there, also one that has been playing.
    release_all(sink);
    rewind(line);
}

void Sequencer::begin_pattern(const Playing& playing) noexcept {
    if (shares_tracks_) {
        return; // Tracks and effects belong to the supertrack.
    }
    for (std::size_t t = 0; t < entries_[playing.entry].pattern->tracks; ++t) {
        tracks_[entries_[playing.entry].first_track + t].detach();
        effects_at(playing, t).forget();
    }
}

void Sequencer::free_row(const Playing& playing) noexcept {
    for (std::size_t t = 0; t < entries_[playing.entry].pattern->tracks; ++t) {
        delayed_at(playing, t) = {};
        began_note_at(playing, t) = 0;
        if (!shares_tracks_) {
            effects_at(playing, t).line = {};
        }
    }
    row_used_[playing.row] = 0;
}

void Sequencer::select_patterns(SequencerSink& sink) noexcept {
    std::erase_if(playing_patterns_, [&](const Playing& playing) {
        if (line_ < entries_[playing.entry].end) {
            return false;
        }
        end_pattern(playing, sink);
        free_row(playing);
        return true;
    });
    for (; next_entry_ < entries_.size() && entries_[next_entry_].start <= line_; ++next_entry_) {
        if (!plays_at(entries_[next_entry_], line_)) {
            continue;
        }
        const auto row = std::find(row_used_.begin(), row_used_.end(), std::uint8_t{0});
        if (row == row_used_.end()) {
            continue; // Counted in dropped_patterns_.
        }
        *row = 1;
        playing_patterns_.push_back(
            playing_at(next_entry_, static_cast<std::size_t>(row - row_used_.begin())));
        begin_pattern(playing_patterns_.back());
    }
    find_active_supertracks();
}

void Sequencer::play_line(SequencerSink& sink) noexcept {
    waiting_ = false;
    // Every line ends the effects of the line before, but not their memory.
    for_each_track([](Track& /*track*/, Effects& effects) {
        effects.sliding = false;
        effects.velocity_slide = 0;
        effects.arpeggio = 0;
        effects.line = {};
    });
    for (const auto& playing : playing_patterns_) {
        const auto& entry = entries_[playing.entry];
        const auto line = static_cast<std::uint32_t>(line_ - entry.start);
        // The last track that didn't belong to another one, so that a line takes one pass.
        std::optional<std::uint32_t> target;
        for (std::uint32_t t = 0; t < entry.pattern->tracks; ++t) {
            auto event = live_.event_at(entry.source, t, line);
            const bool for_previous = event.note == core::NoteEvent::previous_track;
            const bool waits = is_delayed(event) && !for_previous;
            if (for_previous) {
                event.note = 0;
            } else {
                target = t;
            }
            delayed_at(playing, t) = {event, waits};
            if (waits) {
                waiting_ = true;
                continue;
            }
            if (target && !is_delayed(event)) {
                play_cell(resolve(event, entry, *target, line), playing, *target, sink);
            }
            const bool ignored = event.effect == engine::jump
                                     ? ignores_jumps_ || endless_
                                     : event.effect == stop_song && endless_;
            if (!ignored) {
                flow_.apply(event.effect, event.value, line_, entry.start);
            }
            if (!for_previous && LivePatterns::changed_by(event.effect)) {
                change_patterns(event, entry, line);
            }
        }
    }
}

void Sequencer::play_cell(const core::NoteEvent& event, const Playing& playing, std::size_t track,
                          SequencerSink& sink) noexcept {
    const auto& entry = entries_[playing.entry];
    auto& target = tracks_[entry.first_track + track];
    const auto before = target.note;
    handle(event, target, effects_at(playing, track), sink);
    if (target.note != before) {
        target.slot = entry.slot;
        began_note_at(playing, track) = 1;
    }
    const auto& line = effects_at(playing, track).line;
    if (event.note == core::NoteEvent::note_off ||
        (event.effect == cut && line.cuts_note && line.cut_tick < ticks_per_line())) {
        began_note_at(playing, track) = 0;
    }
}

void Sequencer::play_delayed(SequencerSink& sink) noexcept {
    if (next_delay() < tick_parts) {
        play_due(next_delay_, sink);
    }
}

void Sequencer::play_due(std::uint32_t part, SequencerSink& sink) noexcept {
    next_delay_ = tick_parts;
    if (!waiting_) {
        return;
    }
    const auto now = static_cast<std::uint32_t>(tick_) * tick_parts + part;
    for (const auto& playing : playing_patterns_) {
        const auto& entry = entries_[playing.entry];
        for (std::uint32_t t = 0; t < entry.pattern->tracks; ++t) {
            auto& delayed = delayed_at(playing, t);
            if (delayed.waiting && due(delayed.event) <= now) {
                delayed.waiting = false;
                auto event = delayed.event;
                if (live_.changed(entry.source, t)) {
                    // Another cell may have taken its place since the line began.
                    event = live_.event_at(entry.source, t,
                                           static_cast<std::uint32_t>(line_ - entry.start));
                }
                event.effect = 0;
                play_cell(event, playing, t, sink);
            }
        }
    }
    find_next_delay();
}

void Sequencer::find_next_delay() noexcept {
    next_delay_ = tick_parts;
    if (!waiting_) {
        return;
    }
    waiting_ = false;
    const auto now = static_cast<std::uint32_t>(std::max(tick_, 0)) * tick_parts;
    for (const auto& playing : playing_patterns_) {
        for (std::size_t t = 0; t < entries_[playing.entry].pattern->tracks; ++t) {
            const auto& delayed = delayed_at(playing, t);
            if (delayed.waiting) {
                waiting_ = true;
                // After an edit of the tempo, a cell may be overdue.
                next_delay_ = std::min(next_delay_, std::max(due(delayed.event), now) - now);
            }
        }
    }
}

std::uint32_t Sequencer::due(const core::NoteEvent& event) const noexcept {
    if (event.effect == delay) {
        return event.value * tick_parts;
    }
    const auto parts = (event.effect - std::uint32_t{first_line_delay}) *
                       static_cast<std::uint32_t>(ticks_per_line());
    return project_->whole_tick_delays ? parts / tick_parts * tick_parts : parts;
}

std::uint32_t Sequencer::random_between(std::uint32_t a, std::uint32_t b) noexcept {
    const auto [low, high] = std::minmax(a, b);
    return low + random_.below(high - low + 1);
}

core::NoteEvent Sequencer::resolve(core::NoteEvent event, const Entry& entry, std::uint32_t track,
                                   std::uint32_t line) noexcept {
    const auto first = high_byte(event.value);
    const auto last = low_byte(event.value);
    switch (event.effect) {
    case probability:
    case probability_and_velocity:
        if (random_.below(automation_max) >= event.value) {
            return {};
        }
        if (event.effect == probability_and_velocity) {
            event.velocity = static_cast<std::uint8_t>(random_between(1, 129));
        }
        return event;
    case random_value:
        event.value = static_cast<std::uint16_t>(
            random_.below(std::min<std::uint32_t>(event.value, automation_max) + 1));
        return event;
    case random_value_between:
        event.value = static_cast<std::uint16_t>(
            random_between(first * automation_max / 0xFF, last * automation_max / 0xFF));
        return event;
    case note_from_line:
        line = event.value;
        break;
    case note_from_lines:
        line = random_between(first, last);
        break;
    case note_from_track:
        track = event.value;
        break;
    case note_from_tracks:
        track = random_between(first, last);
        break;
    case note_from_first_track:
        track = 0;
        line = event.value;
        break;
    case note_from_lines_of_first_track:
        track = 0;
        line = random_between(first, last);
        break;
    default:
        return event;
    }

    const auto source = live_.event_at(entry.source, track, line);
    if (!has_pitch(source) && source.note != core::NoteEvent::note_off &&
        source.note != core::NoteEvent::stop_module) {
        return {};
    }
    if (source.note == core::NoteEvent::set_pitch) {
        const std::int32_t higher = is_note(event.note) ? event.note - note_c5 : 0;
        event.note = source.note;
        event.value = static_cast<std::uint16_t>(
            std::clamp(source.value - higher * semitone, 0, modules::pitch_base));
    } else if (is_note(source.note) && is_note(event.note)) {
        event.note =
            static_cast<std::uint8_t>(std::clamp(source.note + event.note - note_c5, 1, last_note));
    } else {
        event.note = source.note;
    }
    if (event.module == 0) {
        event.module = source.module;
    }
    return event;
}

void Sequencer::change_patterns(const core::NoteEvent& event, const Entry& entry,
                                std::uint32_t line) noexcept {
    const auto first = high_byte(event.value);
    const auto second = low_byte(event.value);
    const auto slot = entry.source;
    switch (event.effect) {
    case delete_cell:
        if (random_.below(256) <= second) {
            live_.set_event(slot, first, line, {});
        }
        break;
    case rotate_track:
        live_.rotate(slot, first, second);
        break;
    case engine::continue_rhythm:
        live_.continue_rhythm(slot, first, second);
        break;
    case copy_to_pattern:
        if (const auto other = live_.named(static_cast<std::uint8_t>(second))) {
            live_.copy_track(slot, *other, first);
        }
        break;
    case copy_from_pattern:
        if (const auto other = live_.named(static_cast<std::uint8_t>(second))) {
            live_.copy_track(*other, slot, first);
        }
        break;
    case write_random:
        write_random_value(entry, second, line, first);
        break;
    default:
        break;
    }
}

void Sequencer::write_random_value(const Entry& entry, std::uint32_t track, std::uint32_t line,
                                   std::uint32_t first) noexcept {
    // The first track has the lowest and the highest value and the column, below each other.
    const auto setting = [&](std::uint32_t i) {
        return live_.event_at(entry.source, 0, first + i).value;
    };
    const auto value = random_between(setting(0), setting(1));
    const auto byte = static_cast<std::uint8_t>(value & 0xFFU);
    auto event = live_.event_at(entry.source, track, line);
    switch (setting(2)) {
    case note_column:
        event.note = static_cast<std::uint8_t>(std::min<std::uint32_t>(value, last_note));
        break;
    case velocity_column:
        event.velocity = static_cast<std::uint8_t>(
            std::min<std::uint32_t>(value, modules::max_velocity / 2) + 1);
        break;
    case module_column:
        event.module = static_cast<std::uint16_t>(value + 1);
        break;
    case controller_column:
        event.controller = byte;
        break;
    case effect_column:
        event.effect = byte;
        break;
    case high_value_column:
        event.value = static_cast<std::uint16_t>(std::uint32_t{byte} << 8U | low_byte(event.value));
        break;
    case low_value_column:
        event.value = static_cast<std::uint16_t>(high_byte(event.value) << 8U | byte);
        break;
    case value_column:
        event.value = static_cast<std::uint16_t>(value);
        break;
    default:
        return;
    }
    live_.set_event(entry.source, track, line, event);
}

void Sequencer::start_note(std::int32_t module, std::uint8_t key, Track& track, Effects& effects,
                           SequencerSink& sink) noexcept {
    release(track, sink);
    track.module = module;
    track.note = ++last_note_;
    track.key = key;
    track.held = true;
    effects.vibrato_phase = 0;
    sink.send(static_cast<std::size_t>(module), {.type = EventType::note_on,
                                                 .value = effects.pitch,
                                                 .velocity = effects.velocity,
                                                 .note = track.note,
                                                 .key = key - 1,
                                                 .lane = track.lane});
}

void Sequencer::send_pitch(const Track& track, std::int32_t pitch, SequencerSink& sink) noexcept {
    if (track.note != 0) {
        sink.send(static_cast<std::size_t>(track.module),
                  {.type = EventType::pitch,
                   .value = std::min(pitch, modules::pitch_base),
                   .note = track.note});
    }
}

void Sequencer::send_velocity(const Track& track, std::int32_t velocity,
                              SequencerSink& sink) noexcept {
    if (track.note != 0) {
        sink.send(static_cast<std::size_t>(track.module),
                  {.type = EventType::velocity, .velocity = velocity, .note = track.note});
    }
}

void Sequencer::handle(const core::NoteEvent& event, Track& track, Effects& effects,
                       SequencerSink& sink) noexcept {
    // Without a module, "set pitch" does nothing but leaves the rest of the cell.
    const bool has_note =
        is_note(event.note) || (event.note == core::NoteEvent::set_pitch && event.module != 0);
    // With slide to note, the note is the target instead of a new note. The original doesn't do
    // this if the cell also changes a controller.
    const bool slides_to_note = event.effect == slide_to_note && event.controller == 0;
    const bool starts_note = has_note && !slides_to_note;
    const std::int32_t event_module = std::int32_t{event.module} - 1;

    if (starts_note && playable(event_module)) {
        effects.velocity = event.velocity == 0
                               ? modules::max_velocity
                               : std::min((event.velocity - 1) * 2, modules::max_velocity);
        effects.pitch = pitch_of(event_module, event);
        effects.bend_base = effects.pitch;
        effects.last_target = effects.pitch;
        const auto key = is_note(event.note) ? event.note : nearest_note(event.value);
        start_note(event_module, key, track, effects, sink);
    }
    if (event.note == core::NoteEvent::note_off) {
        release(track, sink);
    } else if (event.note == core::NoteEvent::all_notes_off) {
        sink.send_to_all({.type = EventType::all_notes_off});
    } else if (event.note == core::NoteEvent::stop_all) {
        sink.send_to_all({.type = EventType::stop});
    }

    if (event.velocity != 0 && !starts_note && track.note != 0) {
        effects.velocity = std::min((event.velocity - 1) * 2, modules::max_velocity);
        send_velocity(track, effects.velocity, sink);
    }

    // Without a module number, controllers and effects go to the module that played last.
    const std::int32_t module = event.module != 0 ? event_module : track.module;
    if (event.controller != 0 && playable(module)) {
        const bool for_voice = event.module == 0 || event.note != 0;
        sink.automate(static_cast<std::size_t>(module), event.controller, event.value, for_voice,
                      for_voice ? track.note : 0);
    }
    if (event.note == core::NoteEvent::stop_module && playable(module)) {
        stop_module(module, sink);
    }
    set_effect(event, module, track, effects, sink);
}

void Sequencer::stop_module(std::int32_t module, SequencerSink& sink) noexcept {
    for_each_track([&](Track& track, Effects& /*effects*/) {
        if (track.module == module) {
            track.held = false;
        }
    });
    sink.send(static_cast<std::size_t>(module), {.type = EventType::stop});
}

void Sequencer::set_effect(const core::NoteEvent& event, std::int32_t module, const Track& track,
                           Effects& effects, SequencerSink& sink) noexcept {
    const auto set_speed = [&] {
        if (event.value != 0) {
            effects.slide_speed = static_cast<std::uint16_t>(event.value * slide_unit);
        }
    };
    const auto slide = [&] {
        effects.sliding = true;
        set_speed();
    };
    const auto bend = [&](std::int32_t change) {
        const auto pitch = limit_pitch(effects.bend_base + change);
        // Without a change, the pitch stays where a vibrato has left it.
        if (std::exchange(effects.pitch, pitch) != pitch) {
            send_pitch(track, pitch, sink);
        }
    };
    const auto slide_once = [&](std::int32_t change) {
        effects.slide_to(std::min(limit_pitch(effects.pitch + change), modules::pitch_base));
        send_pitch(track, effects.pitch, sink);
    };
    auto& line = effects.line;
    switch (event.effect) {
    case slide_up:
        slide();
        effects.target_pitch = -modules::pitch_base;
        break;
    case slide_down:
        slide();
        effects.target_pitch = lowest_pitch;
        break;
    case slide_to_note:
        slide();
        if (has_pitch(event) && event.module != 0) {
            effects.last_target = pitch_of(module, event);
            effects.target_pitch = effects.last_target;
        } else if (has_pitch(event)) {
            // Without a module, the note itself doesn't count: back to the last one, with its bend.
            effects.target_pitch = effects.last_target + effects.pitch - effects.bend_base;
        }
        if (event.note == core::NoteEvent::set_pitch) {
            // The value is the pitch, so the slide takes the whole line.
            effects.slide_speed =
                std::max(std::abs(effects.target_pitch - effects.pitch) / ticks_per_line(), 1);
        }
        break;
    case vibrato:
        line.vibrato = true;
        if (event.value != 0) {
            effects.vibrato = event.value;
        }
        break;
    case bend_up:
        bend(-std::int32_t{event.value});
        break;
    case bend_down:
        bend(event.value);
        break;
    case relative_offset:
        if (playable(module) && (track.note != 0 || event.module != 0)) {
            sink.send(static_cast<std::size_t>(module),
                      {.type = EventType::relative_offset,
                       .value = std::min<std::int32_t>(event.value, modules::automation_max),
                       .note = track.note});
        }
        break;
    case arpeggio:
        effects.arpeggio = event.value;
        break;
    case sample_offset:
        if (playable(module) && (track.note != 0 || event.module != 0)) {
            sink.send(
                static_cast<std::size_t>(module),
                {.type = EventType::sample_offset, .value = event.value * 256, .note = track.note});
        }
        break;
    case velocity_slide:
        effects.velocity_slide = velocity_change(event.value);
        break;
    case fine_slide_up:
        set_speed();
        slide_once(-effects.slide_speed);
        break;
    case fine_slide_down:
        set_speed();
        slide_once(effects.slide_speed);
        break;
    case set_flags:
    case reset_flags:
        if (playable(module)) {
            const auto flags = module_flags(event.value);
            const bool set = event.effect == set_flags;
            sink.change_flags(static_cast<std::size_t>(module), set ? flags : 0, set ? 0 : flags);
        }
        break;
    case tune:
        if (playable(module)) {
            set_tuning(static_cast<std::size_t>(module), event.value);
        }
        break;
    case engine::retrigger:
        line.retrigger = event.value;
        break;
    case fine_velocity_slide:
        effects.velocity = std::clamp(effects.velocity + fine_velocity_change(event.value), 0,
                                      modules::max_velocity);
        send_velocity(track, effects.velocity, sink);
        break;
    case cut:
        line.cut_tick = static_cast<std::uint16_t>(low_byte(event.value));
        line.cuts_velocity = high_byte(event.value) == 0x10;
        line.cuts_note = !line.cuts_velocity;
        break;
    case set_options:
        options_ =
            static_cast<std::uint8_t>((options_ | high_byte(event.value)) & ~low_byte(event.value));
        break;
    case bind_midi:
        if (playable(module)) {
            sink.bind_midi(static_cast<std::size_t>(module),
                           static_cast<std::uint8_t>(high_byte(event.value)),
                           static_cast<std::uint8_t>(low_byte(event.value)));
        }
        break;
    default: // resolve(), is_delayed() and Flow have the rest.
        break;
    }
}

void Sequencer::set_tuning(std::size_t module, std::uint16_t value) noexcept {
    auto& tuning = tuning_[module];
    if (const auto note = static_cast<std::int32_t>(high_byte(value)); note != 0) {
        tuning.relative_note = note - tuning_center;
    }
    if (const auto fine = static_cast<std::int32_t>(low_byte(value)); fine != 0) {
        tuning.finetune = (fine - tuning_center) * semitone / (tuning_center - 1);
    }
}

void Sequencer::continue_effects(Track& track, Effects& effects, SequencerSink& sink) noexcept {
    const auto& line = effects.line;
    if (line.retrigger != 0 && tick_ > 0 && tick_ % line.retrigger == 0 && track.held) {
        start_note(track.module, track.key, track, effects, sink);
    }
    const auto skipped = [&](Option option) { return tick_ == 0 && (options_ & option) != 0; };
    bool pitch_changed = false;
    if (effects.sliding && !skipped(no_slide_on_first_tick)) {
        if (effects.pitch < effects.target_pitch) {
            effects.slide_to(std::min(effects.pitch + effects.slide_speed, effects.target_pitch));
        } else {
            effects.slide_to(std::max(effects.pitch - effects.slide_speed, effects.target_pitch));
        }
        pitch_changed = true;
    }
    std::int32_t pitch = effects.pitch;
    if (line.vibrato) {
        // A frequency of 0x20 is one period per line. After the line, the pitch stays where it is.
        pitch += vibrato_offset(effects.vibrato_phase, low_byte(effects.vibrato));
        const auto step = high_byte(effects.vibrato) * (vibrato_cycle / 0x20) /
                          static_cast<std::uint32_t>(ticks_per_line());
        effects.vibrato_phase = (effects.vibrato_phase + step) % vibrato_cycle;
        effects.has_arpeggio = false;
        pitch_changed = true;
    } else if (effects.arpeggio != 0) {
        if (tick_ % 3 == 1) {
            pitch -= (effects.arpeggio >> 8U) * semitone;
        } else if (tick_ % 3 == 2) {
            pitch -= (effects.arpeggio & 0xFF) * semitone;
        }
        effects.has_arpeggio = true;
        pitch_changed = true;
    } else if (effects.has_arpeggio) {
        effects.has_arpeggio = false; // Back to the note itself.
        pitch_changed = true;
    }
    if (pitch_changed) {
        send_pitch(track, pitch, sink);
    }
    if (effects.velocity_slide != 0 && !skipped(no_velocity_slide_on_first_tick)) {
        effects.velocity =
            std::clamp(effects.velocity + effects.velocity_slide, 0, modules::max_velocity);
        send_velocity(track, effects.velocity, sink);
    }
    if (tick_ == line.cut_tick) {
        if (line.cuts_note) {
            release(track, sink);
        } else if (line.cuts_velocity) {
            effects.velocity = 0;
            send_velocity(track, effects.velocity, sink);
        }
    }
}

void Sequencer::release(Track& track, SequencerSink& sink) noexcept {
    if (track.held) {
        track.held = false;
        sink.send(static_cast<std::size_t>(track.module),
                  {.type = EventType::note_off, .note = track.note});
    }
}

void Sequencer::end_pattern(const Playing& playing, SequencerSink& sink) noexcept {
    const auto& entry = entries_[playing.entry];
    if (shares_tracks_ && keeps_notes(entry)) {
        return;
    }
    for (std::size_t t = 0; t < entry.pattern->tracks; ++t) {
        // On a supertrack, this can be the note of another pattern that has replaced its own.
        if (!shares_tracks_ || began_note_at(playing, t) != 0) {
            release(tracks_[entry.first_track + t], sink);
        }
    }
}

void Sequencer::release_all(SequencerSink& sink) noexcept {
    for_each_track([&](Track& track, Effects& /*effects*/) { release(track, sink); });
}

void Sequencer::release_lane(std::uint64_t lane, std::size_t module, SequencerSink& sink) noexcept {
    const auto owner = static_cast<std::uint32_t>(lane >> 32U);
    const auto track = static_cast<std::size_t>(lane & 0xFFFFFFFFU);
    std::size_t first = 0;
    std::size_t count = 0;
    if (shares_tracks_) {
        const auto found = std::ranges::find_if(supertracks_, [&](const Supertrack& supertrack) {
            return static_cast<std::uint32_t>(supertrack.row) == owner;
        });
        if (found != supertracks_.end()) {
            first = found->first_track;
            count = found->tracks;
        }
    } else if (const auto index = entry_of_slot(owner); index != no_entry) {
        first = entries_[index].first_track;
        count = entries_[index].pattern->tracks;
    }
    if (track < count && tracks_[first + track].module == static_cast<std::int32_t>(module)) {
        release(tracks_[first + track], sink);
    }
}

bool Sequencer::playable(std::int64_t module) const noexcept {
    return (module > 0 || output_playable_) && project_->has_module(module); // 0 is the output.
}

std::int32_t Sequencer::pitch_of(std::int32_t module, const core::NoteEvent& event) const noexcept {
    std::int32_t pitch = event.note == core::NoteEvent::set_pitch
                             ? std::int32_t{event.value}
                             : modules::pitch_base - (event.note - 1) * semitone;
    pitch -= tuning_of(module);
    return std::min(pitch, modules::pitch_base);
}

std::int32_t Sequencer::tuning_of(std::int64_t module) const noexcept {
    if (!playable(module)) {
        return 0;
    }
    const auto& tuning = tuning_[static_cast<std::size_t>(module)];
    return std::clamp(tuning.finetune, -max_tuning, max_tuning) +
           std::clamp(tuning.relative_note, -128, 128) * semitone;
}

SongLength Sequencer::song_length(std::uint32_t sample_rate) const {
    struct Change {
        std::int64_t line = 0;
        std::int64_t start = 0; ///< Of the pattern.
        std::uint8_t effect = 0;
        std::uint16_t value = 0;
    };
    // Clones share their pattern's list.
    std::map<const core::Pattern*, std::vector<Change>> by_pattern;
    std::vector<Change> changes;
    for (const auto& entry : entries_) {
        if (entry.silent) {
            continue;
        }
        const auto [it, added] = by_pattern.try_emplace(entry.pattern);
        if (added) {
            const auto& pattern = *entry.pattern;
            const auto count = std::min<std::uint64_t>(
                pattern.events.size(), std::uint64_t{pattern.lines} * pattern.tracks);
            for (std::size_t i = 0; i < count; ++i) {
                const auto& event = pattern.events[i];
                if (Flow::changed_by(event.effect)) {
                    it->second.push_back({static_cast<std::int64_t>(i / pattern.tracks), 0,
                                          event.effect, event.value});
                }
            }
        }
        for (const auto& change : it->second) {
            if (entry.start + change.line >= 0) {
                changes.push_back(
                    {entry.start + change.line, entry.start, change.effect, change.value});
            }
        }
    }
    // Within a line, the order of entries_ is the order of playing.
    std::stable_sort(changes.begin(), changes.end(),
                     [](const Change& a, const Change& b) { return a.line < b.line; });

    constexpr auto limit = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t total = 0; // With 8 fractional bits. Stops at the limit.
    std::int64_t line = 0;
    auto flow = initial_flow();
    auto next = changes.cbegin();
    const auto advance_to = [&](std::int64_t end) {
        const auto lines = static_cast<std::uint64_t>(end - line);
        const std::uint64_t length = std::uint64_t{tick_length(sample_rate, flow.bpm)} *
                                     static_cast<std::uint32_t>(flow.ticks_per_line);
        total = lines > (limit - total) / length ? limit : total + lines * length;
        line = end;
    };

    // Stretches of lines without changes, by the change that follows them and by what is set there.
    // The value is the first line that was played. The song repeats once a jump leads into one.
    using Stretch = std::tuple<std::ptrdiff_t, std::int32_t, std::int32_t, std::uint8_t>;
    std::map<Stretch, std::int64_t> played;
    bool jumped = false;
    // Hostile songs could take very long to repeat.
    std::uint64_t steps_left = std::uint64_t{changes.size()} * 4 + 100'000;
    while (true) {
        for (; next != changes.cend() && next->line == line; ++next) {
            if (--steps_left == 0) {
                return {total >> 8U, true};
            }
            flow.apply(next->effect, next->value, line, next->start);
        }
        if (flow.stop) {
            return {total >> 8U, false};
        }
        // A line that jumps away is a stretch of its own, with a negative number.
        const auto following = next - changes.cbegin();
        const auto [stretch, added] = played.try_emplace(
            {flow.jump ? -following : following, flow.bpm, flow.ticks_per_line, flow.jump_mode},
            line);
        if (jumped && !added && stretch->second <= line) {
            return {total >> 8U, true};
        }
        stretch->second = std::min(stretch->second, line);

        const auto target = std::exchange(flow.jump, std::nullopt);
        jumped = target.has_value();
        if (!jumped) {
            advance_to(next == changes.cend() ? song_lines_ : next->line);
        } else {
            advance_to(line + 1);
            line = *target;
            next = std::lower_bound(changes.cbegin(), changes.cend(), line,
                                    [](const Change& a, std::int64_t b) { return a.line < b; });
        }
        if (line >= song_lines_) {
            return {total >> 8U, false};
        }
    }
}

} // namespace tracker::engine
