#pragma once

#include "core/project.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

/// The changes that an editor makes inside one pattern. They check their arguments, and leave the
/// pattern alone if they return false. Parts of a block outside the pattern are ignored.
namespace tracker::core {

/// Limits for what can be made here. Files may exceed them within the readers' own limits.
struct EditLimits {
    static constexpr std::uint32_t tracks = 256;
    static constexpr std::uint32_t lines = 65536;
    /// Of one pattern. Every edit copies the song, so patterns can't be large both ways.
    static constexpr std::uint32_t cells = 1U << 18U;
    static constexpr std::size_t slots = 65536; ///< Of modules, and of patterns.
    /// Nothing is moved farther than this from the origin, on the timeline or among the modules.
    static constexpr std::int32_t position = 1 << 24;
    /// Sizes of modules in the module view; 256 is normal.
    static constexpr std::uint32_t smallest_module = 64;
    static constexpr std::uint32_t largest_module = 1024;
    static constexpr std::int32_t module_layers = 8;
};

/// The highest note that has a name, B9. Notes count from 1.
inline constexpr std::uint8_t highest_note = 120;
/// Velocity plus one, as in events.
inline constexpr std::uint8_t highest_velocity = 129;

/// The pitch of a note as "set pitch" has it. Lower values are higher.
[[nodiscard]] std::uint16_t pitch_value(std::uint8_t note) noexcept;

/// The columns of a cell.
enum class Field : std::uint8_t { note, velocity, module, controller, effect, value };
inline constexpr std::size_t field_count = 6;

[[nodiscard]] std::uint32_t field_value(const NoteEvent& event, Field field) noexcept;
/// The value has to fit.
void set_field(NoteEvent& event, Field field, std::uint32_t value) noexcept;
/// The highest value that a user can choose.
[[nodiscard]] std::uint32_t field_limit(Field field) noexcept;

/// Some of the columns.
class Columns {
public:
    constexpr Columns() = default;
    constexpr explicit Columns(Field field) : bits_(bit(field)) {}

    [[nodiscard]] static constexpr Columns all() {
        Columns columns;
        columns.bits_ = (1U << field_count) - 1;
        return columns;
    }
    [[nodiscard]] constexpr bool contains(Field field) const { return (bits_ & bit(field)) != 0; }
    [[nodiscard]] constexpr bool empty() const { return bits_ == 0; }
    constexpr void toggle(Field field) { bits_ ^= bit(field); }
    /// Those that both have.
    [[nodiscard]] constexpr Columns operator&(const Columns& other) const {
        Columns columns;
        columns.bits_ = bits_ & other.bits_;
        return columns;
    }

    bool operator==(const Columns&) const = default;

private:
    [[nodiscard]] static constexpr std::uint32_t bit(Field field) {
        return 1U << static_cast<std::uint32_t>(field);
    }
    std::uint32_t bits_ = 0;
};

/// A rectangle of cells.
struct Block {
    std::uint32_t track = 0;
    std::uint32_t line = 0;
    std::uint32_t tracks = 1;
    std::uint32_t lines = 1;

    [[nodiscard]] bool contains(std::uint32_t t, std::uint32_t l) const noexcept {
        return t >= track && t - track < tracks && l >= line && l - line < lines;
    }
    bool operator==(const Block&) const = default;
};

/// Copied cells, line by line.
struct Clip {
    std::uint32_t tracks = 0;
    std::uint32_t lines = 0;
    std::vector<NoteEvent> events;
    Columns columns = Columns::all(); ///< The others are empty, and aren't pasted.
};

/// The size is limited, in lines first.
[[nodiscard]] Pattern make_pattern(std::uint32_t tracks, std::uint32_t lines);
/// A symmetric picture that differs from seed to seed, so that patterns can be told apart.
[[nodiscard]] std::array<std::byte, 32> make_icon(std::uint32_t seed);
/// Where a pixel of an icon is: the byte, and the bit in it. Rows have 16 bits, in the order of a
/// PC. That the left pixel is the highest bit is a guess.
struct IconPixel {
    static constexpr int side = 16;

    std::size_t byte = 0;
    std::byte bit{};

    constexpr IconPixel(int x, int y)
        : byte(static_cast<std::size_t>(y * 2 + (side - 1 - x) / 8)),
          bit(std::byte{1} << ((side - 1 - x) % 8)) {}
    [[nodiscard]] constexpr bool in(const std::array<std::byte, 32>& icon) const {
        return (icon[byte] & bit) != std::byte{0};
    }
};
/// Null if the cell is outside the pattern. Repairs a pattern that stores too few events.
[[nodiscard]] NoteEvent* cell(Pattern& pattern, std::uint32_t track, std::uint32_t line);
/// False if the size is 0 or exceeds a limit that the pattern didn't exceed before.
bool resize_pattern(Pattern& pattern, std::uint32_t tracks, std::uint32_t lines);
/// Halves the lines. An event of an odd line moves up if there is none above it, and is lost
/// otherwise. False for a single line.
bool shrink_pattern(Pattern& pattern);
/// Doubles the lines, with an empty one after each. False if there would be too many.
bool expand_pattern(Pattern& pattern);

[[nodiscard]] Clip copy_block(const Pattern& pattern, const Block& block,
                              Columns columns = Columns::all());
void clear_block(Pattern& pattern, const Block& block, Columns columns = Columns::all());
/// Overwrites the cells from here on. What doesn't fit is left out.
void paste(Pattern& pattern, std::uint32_t track, std::uint32_t line, const Clip& clip);
/// Fills only what is empty: a note with its velocity and module where there is none of the three,
/// and a controller and effect with their value likewise.
void paste_and_mix(Pattern& pattern, std::uint32_t track, std::uint32_t line, const Clip& clip);
/// Moves the lines from here on down, or up over this one. Only on the given tracks.
void insert_line(Pattern& pattern, std::uint32_t line, std::uint32_t track, std::uint32_t tracks);
void delete_line(Pattern& pattern, std::uint32_t line, std::uint32_t track, std::uint32_t tracks);
/// Changes notes, and the values of "set pitch". False if one would leave the range.
bool transpose_block(Pattern& pattern, const Block& block, std::int32_t semitones);

/// Moves the lines down, or up if negative. Those that leave the block come in at its other end.
void shift_block(Pattern& pattern, const Block& block, Columns columns, std::int64_t lines);
void reverse_block(Pattern& pattern, const Block& block, Columns columns);
/// Spreads the events of each track over the block, with the same distance between them. Whole
/// cells only. False if there are none.
bool place_evenly(Pattern& pattern, const Block& block);
/// Replaces one value of a column by another. False if it isn't there.
bool replace_in_block(Pattern& pattern, const Block& block, Field field, std::uint32_t from,
                      std::uint32_t to);
/// Writes an effect with its value into every cell, or into those with a note. False if there is
/// none.
bool set_effect(Pattern& pattern, const Block& block, std::uint8_t effect, std::uint16_t value,
                bool only_notes);

/// The value of a module's controller, as patterns give it.
struct Control {
    std::uint8_t number = 0; ///< 1-based.
    std::uint16_t value = 0;

    bool operator==(const Control&) const = default;
};

/// Sets a controller in a cell, in place of another one. False if the cell has an effect, which
/// would use the same value, or a note that would play another module.
bool write_control(Pattern& pattern, std::uint32_t track, std::uint32_t line, std::size_t module,
                   Control control);
/// Writes each into an empty cell of its own, from here on to the right and then on the lines
/// below. False if there aren't enough of them; then nothing changes.
bool write_controls(Pattern& pattern, std::uint32_t track, std::uint32_t line, std::size_t module,
                    std::span<const Control> controls);

enum class Curve : std::uint8_t { linear, slow_start, slow_end, s_shape, count };

/// How values change from the first to the last line of a block.
struct Transition {
    Curve curve = Curve::linear;
    bool ping_pong = false;    ///< Every repeat goes there and back.
    std::uint32_t step = 1;    ///< Only every so many lines are changed.
    std::uint32_t repeats = 1; ///< Within the block.
    double noise = 0.0;        ///< Random change up to this part of a column's range, up or down.
    std::uint32_t seed = 0;    ///< For the noise.
};

/// Fills the columns between the first and last line of the block, on every track where both have
/// something there. For values, both also need the same controller and effect, which are filled in
/// too. False if there is no such track.
bool interpolate(Pattern& pattern, const Block& block, Columns columns,
                 const Transition& transition = {});
/// Multiplies what is there by a factor that goes from `start` to `end`. Only velocities and
/// values. A note without a velocity counts as one with the highest. False if nothing is there.
bool apply_envelope(Pattern& pattern, const Block& block, Columns columns,
                    const Transition& transition, double start, double end);

} // namespace tracker::core
