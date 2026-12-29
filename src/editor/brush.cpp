#include "editor/brush.h"

#include "modules/module.h"

#include <algorithm>
#include <utility>

namespace tracker::editor {

namespace {

constexpr std::int32_t semitone = 256;
constexpr std::int32_t highest_key = 127;

bool nothing_in(const core::Clip& clip) {
    return std::ranges::all_of(clip.events,
                               [](const auto& event) { return event == core::NoteEvent{}; });
}

} // namespace

bool Brush::has_note(std::uint8_t note) const noexcept {
    const auto first = std::span(clip_.events).first(empty() ? 0 : clip_.tracks);
    return std::ranges::find(first, note, &core::NoteEvent::note) != first.end();
}

void Brush::press(const core::NoteEvent& event) {
    if (held_.empty()) {
        clip_ = {.tracks = 0, .lines = 1, .events = {}, .columns = core::Columns::all()};
    }
    held_.push_back(event.note);
    if (!has_note(event.note) && clip_.tracks < core::EditLimits::tracks) {
        clip_.events.push_back(event);
        ++clip_.tracks;
    }
}

void Brush::release(std::uint8_t note) {
    // The same note can be held on two keyboards.
    if (const auto found = std::ranges::find(held_, note); found != held_.end()) {
        held_.erase(found);
    }
}

bool Brush::set(core::Clip clip) {
    if (nothing_in(clip)) {
        return false;
    }
    clip_ = std::move(clip);
    held_.clear();
    return true;
}

void Brush::draw(core::Pattern& pattern, std::uint32_t track, std::uint32_t line,
                 std::uint32_t first_line, core::Columns columns) const {
    if (empty()) {
        return;
    }
    const auto lines = std::int64_t{clip_.lines};
    const auto row = ((std::int64_t{line} - first_line) % lines + lines) % lines;
    const auto events =
        std::span(clip_.events).subspan(static_cast<std::size_t>(row) * clip_.tracks, clip_.tracks);
    core::paste(pattern, track, line,
                {.tracks = clip_.tracks,
                 .lines = 1,
                 .events = {events.begin(), events.end()},
                 .columns = clip_.columns & columns});
}

AudibleNote note_at(std::int32_t pitch) noexcept {
    const auto key = std::clamp((pitch + semitone / 2) / semitone, 0, highest_key);
    return {.module = 0,
            .key = static_cast<std::uint8_t>(key),
            .bend = pitch - key * semitone,
            .velocity = modules::max_velocity};
}

std::vector<AudibleNote> audible_notes(std::span<const core::NoteEvent> cells, std::size_t module) {
    std::vector<AudibleNote> notes;
    for (const auto& cell : cells) {
        const bool by_pitch = cell.note == core::NoteEvent::set_pitch;
        if (!by_pitch && (cell.note == 0 || cell.note > core::highest_note)) {
            continue;
        }
        auto note = note_at(by_pitch ? modules::pitch_base - cell.value
                                     : (std::int32_t{cell.note} - 1) * semitone);
        note.module =
            cell.module != 0 ? std::uint32_t{cell.module} - 1 : static_cast<std::uint32_t>(module);
        if (cell.velocity != 0) {
            note.velocity = std::min((cell.velocity - 1) * 2, modules::max_velocity);
        }
        notes.push_back(note);
    }
    return notes;
}

formats::WrittenProject write_brush(const core::Clip& clip) {
    core::Project song;
    song.name = "Brush";
    core::Pattern pattern;
    pattern.tracks = clip.tracks;
    pattern.lines = clip.lines;
    pattern.events = clip.events;
    song.patterns.emplace_back().content = std::move(pattern);
    return formats::write_project(song);
}

ReadBrush read_brush(std::span<const std::byte> file) {
    const auto song = formats::read_song(file);
    if (!song.value) {
        return {std::nullopt, song.error};
    }
    for (std::size_t i = 0; i < song.value->patterns.size(); ++i) {
        const auto* const pattern = song.value->pattern_for_slot(i);
        if (pattern == nullptr || pattern->tracks == 0 || pattern->lines == 0) {
            continue;
        }
        // Files may hold larger patterns than can be made here.
        const auto tracks = std::min(pattern->tracks, core::EditLimits::tracks);
        const auto lines = std::min(pattern->lines, core::EditLimits::cells / tracks);
        auto clip = core::copy_block(*pattern, {0, 0, tracks, lines});
        return nothing_in(clip) ? ReadBrush{std::nullopt, "its first pattern is empty"}
                                : ReadBrush{std::move(clip), {}};
    }
    return {std::nullopt, "there is no pattern in it"};
}

} // namespace tracker::editor
