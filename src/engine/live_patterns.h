#pragma once

#include "core/project.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace tracker::engine {

/// The patterns of a project as effects have changed them during playback. The project itself never
/// changes. A pattern is named by its slot in the project.
///
/// Every change that touches whole tracks draws on a budget of cells, so that a hostile song can't
/// keep the audio thread busy. A change that is too large for what is left doesn't happen.
class LivePatterns {
public:
    /// Cells of all patterns together that can have a copy. Later patterns never change.
    static constexpr std::size_t max_cells = std::size_t{1} << 22U;
    static constexpr std::uint32_t max_budget = std::uint32_t{1} << 18U;

    /// Whether an effect changes patterns.
    [[nodiscard]] static constexpr bool changed_by(std::uint8_t effect) noexcept {
        return effect >= 0x38 && effect <= 0x3D;
    }

    /// Copies nothing unless the project has such effects. The project must outlive this.
    explicit LivePatterns(const core::Project& project);

    // Nothing below allocates.

    [[nodiscard]] bool active() const noexcept { return !patterns_.empty(); }
    /// Goes back to the patterns of the project.
    void reset() noexcept;
    /// Takes over the changes to every track that is the same in both projects.
    void continue_from(LivePatterns& earlier) noexcept;
    /// Allows for more changes as time passes.
    void add_budget(std::uint32_t cells) noexcept;

    /// Whether a track differs, or did, from that of the project.
    [[nodiscard]] bool changed(std::size_t slot, std::uint32_t track) const noexcept;
    /// Empty for positions outside the pattern.
    [[nodiscard]] core::NoteEvent event_at(std::size_t slot, std::uint32_t track,
                                           std::uint32_t line) const noexcept;
    /// The first pattern whose name is a byte in hexadecimal: two digits, with capital letters.
    [[nodiscard]] std::optional<std::size_t> named(std::uint8_t name) const noexcept;

    // These ignore patterns, tracks and lines that don't exist.

    void set_event(std::size_t slot, std::uint32_t track, std::uint32_t line,
                   const core::NoteEvent& event) noexcept;
    /// Moves the cells down. Those that leave the end return at the start.
    void rotate(std::size_t slot, std::uint32_t track, std::uint32_t lines) noexcept;
    /// For a track that repeats after `period` lines: makes it go on where its end leaves off.
    void continue_rhythm(std::size_t slot, std::uint32_t track, std::uint32_t period) noexcept;
    /// Copies as many lines as both have.
    void copy_track(std::size_t from, std::size_t to, std::uint32_t track) noexcept;

private:
    struct Track {
        std::uint64_t hash = 0;        ///< Of its cells in the project.
        std::uint32_t changed_run = 0; ///< The run_ in which it was changed last.
    };
    struct Live {
        const core::Pattern* pattern = nullptr; ///< Null if it can't change.
        std::vector<core::NoteEvent> cells;     ///< Track by track. Valid for changed tracks.
        std::vector<Track> tracks;
        std::uint32_t changed_run = 0; ///< The latest of its tracks.
    };

    [[nodiscard]] const Live* find(std::size_t slot, std::uint32_t track) const noexcept;
    /// The cells of a track, ready to be changed. Null if there are none or the budget is used up.
    [[nodiscard]] core::NoteEvent* open(std::size_t slot, std::uint32_t track,
                                        std::uint32_t cost) noexcept;

    const core::Project* project_;
    std::vector<Live> patterns_; ///< By slot. Empty if no effect changes patterns.
    std::array<std::optional<std::size_t>, 256> by_name_;
    std::uint32_t run_ = 1; ///< Counts resets, so that they take no time.
    std::uint32_t budget_ = max_budget;
};

} // namespace tracker::engine
