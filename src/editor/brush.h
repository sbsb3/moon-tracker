#pragma once

#include "core/pattern_edit.h"
#include "core/project.h"
#include "formats/project_file.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

/// Small pieces of patterns that are played and written again and again.
namespace tracker::editor {

/// The last chord that was played, or a block that was copied. Notes belong to one chord as long as
/// one of them is held.
class Brush {
public:
    [[nodiscard]] const core::Clip& clip() const noexcept { return clip_; }
    [[nodiscard]] bool empty() const noexcept { return clip_.events.empty(); }
    /// Whether a note is in its first line.
    [[nodiscard]] bool has_note(std::uint8_t note) const noexcept;

    /// A note begins, or ends: `note` is its number. A chord has one track for each.
    void press(const core::NoteEvent& event);
    void release(std::uint8_t note);
    /// The next note begins a new chord, whatever is held.
    void forget_held() noexcept { held_.clear(); }

    /// False if nothing is in it. Then the brush stays as it is.
    bool set(core::Clip clip);

    /// Draws with it on one line, so that a brush with several lines repeats itself from
    /// `first_line` on, up or down.
    void draw(core::Pattern& pattern, std::uint32_t track, std::uint32_t line,
              std::uint32_t first_line, core::Columns columns) const;

private:
    core::Clip clip_;
    std::vector<std::uint8_t> held_;
};

/// A note as the player takes it.
struct AudibleNote {
    std::uint32_t module = 0; ///< Slot.
    std::uint8_t key = 0;     ///< Zero-based.
    std::int32_t bend = 0;    ///< In 1/256 semitones above the key.
    std::int32_t velocity = 0;

    bool operator==(const AudibleNote&) const = default;
};

/// The key next to a pitch, which is in 1/256 semitones above C0, with the rest as `bend`.
[[nodiscard]] AudibleNote note_at(std::int32_t pitch) noexcept;

/// The notes of these cells, without their controllers and effects. Those without a module number
/// use `module`.
[[nodiscard]] std::vector<AudibleNote> audible_notes(std::span<const core::NoteEvent> cells,
                                                     std::size_t module);

/// A brush's file is a song with a single pattern and no modules. Which columns the brush has isn't
/// kept.
[[nodiscard]] formats::WrittenProject write_brush(const core::Clip& clip);

struct ReadBrush {
    std::optional<core::Clip> clip;
    std::string error;
};
/// Takes the first pattern of any song.
[[nodiscard]] ReadBrush read_brush(std::span<const std::byte> file);

} // namespace tracker::editor
