#pragma once

#include "modules/module.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

/// Arithmetic for modules that send events. Notes are in 1/256 semitones here: unlike pitch values,
/// higher ones are higher notes, and 0 is the lowest one that has a name.
namespace tracker::modules {

inline constexpr std::int32_t semitone = 256;
inline constexpr std::int32_t octave = 12 * semitone;
inline constexpr std::int32_t c5 = 60 * semitone;

[[nodiscard]] constexpr std::int32_t note_of(std::int32_t pitch) noexcept {
    return pitch_base - pitch;
}
[[nodiscard]] constexpr std::int32_t pitch_of(std::int32_t note) noexcept {
    return std::clamp(pitch_base - note, -pitch_base, pitch_base);
}
/// The nearest whole note.
[[nodiscard]] constexpr std::int32_t key_of(std::int32_t note) noexcept {
    return std::clamp((note + semitone / 2) >> 8, 0, 127);
}

[[nodiscard]] constexpr Event note_on_event(NoteId id, std::int32_t note, std::int32_t velocity,
                                            std::uint64_t lane, std::uint32_t offset) noexcept {
    return {.type = EventType::note_on,
            .offset = offset,
            .value = pitch_of(note),
            .velocity = std::clamp(velocity, 0, max_velocity),
            .note = id,
            .key = key_of(note),
            .lane = lane};
}
[[nodiscard]] constexpr Event note_off_event(NoteId id, std::uint32_t offset) noexcept {
    return {.type = EventType::note_off, .offset = offset, .note = id};
}
[[nodiscard]] constexpr Event pitch_event(NoteId id, std::int32_t note,
                                          std::uint32_t offset) noexcept {
    return {.type = EventType::pitch, .offset = offset, .value = pitch_of(note), .note = id};
}
[[nodiscard]] constexpr Event velocity_event(NoteId id, std::int32_t velocity,
                                             std::uint32_t offset) noexcept {
    return {.type = EventType::velocity,
            .offset = offset,
            .velocity = std::clamp(velocity, 0, max_velocity),
            .note = id};
}

/// A level from 0 to automation_max, moved to a range that may be upside down.
[[nodiscard]] constexpr std::int32_t between(std::int32_t first, std::int32_t last,
                                             std::int32_t level) noexcept {
    return static_cast<std::int32_t>(first + (std::int64_t{last} - first) * level / automation_max);
}

/// The notes that a module holds, in the order in which they began, with a value for each. When the
/// latest one ends, the one before it counts again.
class HeldNotes {
public:
    struct Note {
        NoteId id = 0;
        std::int32_t value = 0;
    };

    /// Forgets the oldest one if there are too many.
    void add(NoteId id, std::int32_t value) noexcept {
        remove(id);
        if (count_ == notes_.size()) {
            remove(notes_.front().id);
        }
        notes_[count_++] = {id, value};
    }
    /// True if the note was held.
    bool remove(NoteId id) noexcept {
        const auto end = notes_.begin() + static_cast<std::ptrdiff_t>(count_);
        const auto place =
            std::find_if(notes_.begin(), end, [id](const Note& note) { return note.id == id; });
        if (place == end) {
            return false;
        }
        std::move(place + 1, end, place);
        --count_;
        return true;
    }
    void clear() noexcept { count_ = 0; }

    /// Changes the value of a note. True if it is the latest one.
    bool change(NoteId id, std::int32_t value) noexcept {
        for (std::size_t i = 0; i < count_; ++i) {
            if (notes_[i].id == id) {
                notes_[i].value = value;
                return i + 1 == count_;
            }
        }
        return false;
    }
    /// Null if no note is held.
    [[nodiscard]] const Note* latest() const noexcept {
        return count_ == 0 ? nullptr : &notes_[count_ - 1];
    }
    [[nodiscard]] bool is_latest(NoteId id) const noexcept {
        return count_ != 0 && notes_[count_ - 1].id == id;
    }

private:
    std::array<Note, 64> notes_{};
    std::size_t count_ = 0;
};

/// The note of a scale that is nearest to this one, or the lower of two. A scale has one bit for
/// each note from C on; an empty one changes nothing.
[[nodiscard]] constexpr std::int32_t nearest_in_scale(std::uint32_t scale,
                                                      std::int32_t key) noexcept {
    const auto contains = [scale](std::int32_t note) {
        return (scale >> static_cast<unsigned>((note + 12) % 12) & 1U) != 0;
    };
    // There is a note in every octave, so none is further away than 6.
    for (std::int32_t distance = 0; distance <= 6; ++distance) {
        if (contains(key - distance)) {
            return key - distance;
        }
        if (contains(key + distance)) {
            return key + distance;
        }
    }
    return key;
}

} // namespace tracker::modules
