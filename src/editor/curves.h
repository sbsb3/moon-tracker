#pragma once

#include "core/project.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

/// The curves that modules keep in their data: those of MultiSynth, MultiCtl and WaveShaper, and
/// the waveforms that are drawn for a Generator, an Analog Generator and an FMX.
namespace tracker::editor {

struct CurveInfo {
    enum class Unit : std::uint8_t { number, note, pitch }; ///< Pitches are in 1/256 semitones.
    enum class Store : std::uint8_t { u8, i8, u16, f32 };   ///< 32768 is 1.0 in the last one.

    std::string_view module_type;
    const char* name = "";
    std::uint32_t block = 0; ///< In the module's data.
    std::size_t points = 0;
    std::int32_t min = 0; ///< The range that is offered. Stored values can lie outside.
    std::int32_t max = 0;
    std::int32_t step = 1; ///< Drawn values are multiples of it.
    Store store = Store::u8;
    std::int32_t zero = 0; ///< How 0 is stored.
    Unit input = Unit::number;
    Unit output = Unit::number;
    bool wave = false;   ///< A cycle that repeats, instead of a line from input to output.
    bool silent = false; ///< Whether the original is all 0.
};

using CurveValues = std::vector<std::int32_t>; ///< One for each point.

/// Empty for modules without curves.
[[nodiscard]] std::span<const CurveInfo> curves_of(std::string_view module_type);

/// What the module uses if it has no data.
[[nodiscard]] CurveValues original_curve(const CurveInfo& info);
/// What the module uses: the original one if the data is missing or too short.
[[nodiscard]] CurveValues read_curve(const core::Module& module, const CurveInfo& info);
/// False if there are too few values. Those that can't be stored are limited.
bool write_curve(core::Module& module, const CurveInfo& info, const CurveValues& values);

/// Sets two points, and those between them to a straight line. False if a point doesn't exist.
bool draw_line(CurveValues& values, const CurveInfo& info, std::size_t first,
               std::int32_t first_value, std::size_t last, std::int32_t last_value);

enum class CurveEdit : std::uint8_t { smooth, upside_down, back_to_front };
void edit_curve(CurveValues& values, const CurveInfo& info, CurveEdit edit);

/// Notes have names, and pitches also what is left up to the next note: "C-5 +128".
[[nodiscard]] std::string curve_text(CurveInfo::Unit unit, std::int32_t value);

/// Leads every note to the nearest one of a scale, which has one bit for each note from C on. It
/// must have one at least. Only for curves from pitch to pitch.
[[nodiscard]] CurveValues curve_of_scale(const CurveInfo& info, std::uint32_t scale);
/// The scale that makes this curve, or 0 if there is none.
[[nodiscard]] std::uint32_t scale_of_curve(const CurveInfo& info, const CurveValues& values);

} // namespace tracker::editor
