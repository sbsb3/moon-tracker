#pragma once

#include "formats/import_result.h"
#include "formats/xi_reader.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace tracker::formats {

/// Zero in any field means "nothing here".
struct XmCell {
    static constexpr std::uint8_t last_note = 96;
    static constexpr std::uint8_t note_off = 97;

    std::uint8_t note = 0;       ///< 1 is C-0. 49 plays a sample at 8363 Hz.
    std::uint8_t instrument = 0; ///< Counts from 1.
    std::uint8_t volume = 0;     ///< The volume column, with its own effects.
    std::uint8_t effect = 0;
    std::uint8_t parameter = 0;

    bool operator==(const XmCell&) const = default;
};

struct XmPattern {
    std::uint32_t rows = 64; ///< 1 to 256.
    /// Row by row, a cell for each channel. What is missing at the end is empty.
    std::vector<XmCell> cells;
};

/// A song of FastTracker 2, or one of ProTracker that has been brought into the same shape.
struct XmSong {
    std::string name;
    bool from_mod = false;      ///< Some effects then work differently.
    bool linear_slides = false; ///< Otherwise slides change the period, as on an Amiga.
    std::uint32_t channels = 4; ///< 1 to max_xm_channels.
    std::uint32_t speed = 6;    ///< Ticks per row; not checked, like the next one.
    std::uint32_t bpm = 125;
    std::uint32_t restart = 0;        ///< Where it goes on after the end. Can be too large.
    std::vector<std::uint8_t> orders; ///< Numbers of patterns, of which some may not exist.
    std::vector<XmPattern> patterns;
    std::vector<XiInstrument> instruments;

    [[nodiscard]] XmCell cell(std::size_t pattern, std::uint32_t row,
                              std::uint32_t channel) const noexcept {
        if (pattern >= patterns.size()) {
            return {};
        }
        const auto& cells = patterns[pattern].cells;
        const auto place = std::size_t{row} * channels + channel;
        return place < cells.size() ? cells[place] : XmCell{};
    }
};

inline constexpr std::uint32_t max_xm_channels = 128;
inline constexpr std::uint32_t max_xm_rows = 256;

[[nodiscard]] bool is_xm(std::span<const std::byte> file);

/// Reads a song of FastTracker 2, version 1.04 of the format. A file that ends early gives what is
/// there, with an issue.
[[nodiscard]] ImportResult<XmSong> read_xm(std::span<const std::byte> file);

} // namespace tracker::formats
