#include "editor/curves.h"

#include "editor/notes.h"
#include "modules/analog_generator.h"
#include "modules/event_tools.h"
#include "modules/fmx.h"
#include "modules/generator.h"
#include "modules/multictl.h"
#include "modules/waveshaper.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <format>
#include <utility>

namespace tracker::editor {

namespace {

using Store = CurveInfo::Store;
using Unit = CurveInfo::Unit;

constexpr std::size_t keys = 128;
constexpr std::int32_t semitone = modules::semitone;

// Sorted by module.
constexpr std::array curves{
    CurveInfo{.module_type = modules::AnalogGenerator::static_descriptor.sunvox_type,
              .name = "Drawn waveform",
              .block = 0,
              .points = modules::AnalogGenerator::drawn_size,
              .min = -128,
              .max = 127,
              .store = Store::i8,
              .wave = true},
    CurveInfo{.module_type = modules::Fmx::static_descriptor.sunvox_type,
              .name = "Custom waveform",
              .block = 0,
              .points = modules::Fmx::wave_size,
              .min = -32768,
              .max = 32768,
              .store = Store::f32,
              .wave = true,
              .silent = true},
    CurveInfo{.module_type = modules::Generator::static_descriptor.sunvox_type,
              .name = "Drawn waveform",
              .block = 0,
              .points = modules::Generator::drawn_size,
              .min = -128,
              .max = 127,
              .store = Store::i8,
              .wave = true},
    CurveInfo{.module_type = modules::MultiCtl::static_descriptor.sunvox_type,
              .name = "Value",
              .block = 1,
              .points = modules::MultiCtl::curve_points,
              .max = modules::automation_max,
              .store = Store::u16},
    CurveInfo{.module_type = "MultiSynth",
              .name = "1: velocity by note",
              .block = 0,
              .points = keys,
              .max = 255,
              .input = Unit::note},
    CurveInfo{.module_type = "MultiSynth",
              .name = "2: velocity by velocity",
              .block = 2,
              .points = 257,
              .max = 255},
    CurveInfo{.module_type = "MultiSynth",
              .name = "3: pitch by note",
              .block = 3,
              .points = keys,
              .max = static_cast<std::int32_t>(keys - 1) * semitone,
              .step = semitone,
              .store = Store::u16,
              .zero = 0x4000,
              .input = Unit::note,
              .output = Unit::pitch},
    CurveInfo{.module_type = modules::WaveShaper::static_descriptor.sunvox_type,
              .name = "Wave",
              .block = 0,
              .points = modules::WaveShaper::points,
              .max = 65535,
              .store = Store::u16},
};

std::size_t value_size(Store store) {
    return store == Store::f32 ? 4 : store == Store::u16 ? 2 : 1;
}

constexpr std::int32_t float_max = 16 * 32768; ///< What an FMX takes.

std::int32_t limited(const CurveInfo& info, std::int32_t value) {
    switch (info.store) {
    case Store::u8:
        return std::clamp(value, 0, 255);
    case Store::i8:
        return std::clamp(value, -128, 127);
    case Store::f32:
        return std::clamp(value, -float_max, float_max);
    case Store::u16:
        break;
    }
    return std::clamp(value, -info.zero, 65535 - info.zero);
}

} // namespace

std::span<const CurveInfo> curves_of(std::string_view module_type) {
    const auto found = std::ranges::equal_range(curves, module_type, {}, &CurveInfo::module_type);
    return {found.begin(), found.end()};
}

CurveValues original_curve(const CurveInfo& info) {
    CurveValues values(info.points);
    if (info.silent) {
        return values;
    }
    if (info.wave) {
        // Both Generators begin with the same one.
        const auto& drawing = modules::Generator::default_drawing;
        std::ranges::copy(drawing, values.begin());
        return values;
    }
    for (std::size_t i = 0; i < values.size(); ++i) {
        const auto point = static_cast<std::int32_t>(i);
        if (info.output == Unit::pitch) {
            values[i] = point * semitone;
        } else if (info.input == Unit::note) {
            values[i] = info.max;
        } else {
            // As many points as there are values, or steps of a power of two.
            values[i] = std::min(point * ((info.max + 255) / 256), info.max);
        }
    }
    return values;
}

CurveValues read_curve(const core::Module& module, const CurveInfo& info) {
    // The last block with a number counts.
    const auto data = std::find_if(module.data.rbegin(), module.data.rend(),
                                   [&](const auto& block) { return block.index == info.block; });
    const auto size = value_size(info.store);
    if (data == module.data.rend() || data->bytes.size() < info.points * size) {
        return original_curve(info);
    }
    CurveValues values(info.points);
    for (std::size_t i = 0; i < values.size(); ++i) {
        switch (info.store) {
        case Store::u8:
            values[i] = modules::read_u8(data->bytes, i);
            break;
        case Store::i8:
            values[i] = modules::read_i8(data->bytes, i);
            break;
        case Store::f32: {
            const auto value =
                std::bit_cast<float>(modules::read_u32(data->bytes, i * size)) * 32768.0F;
            // The module takes everything else as 0, NaN too.
            values[i] = std::fabs(value) <= static_cast<float>(float_max)
                            ? static_cast<std::int32_t>(std::lround(value))
                            : 0;
            break;
        }
        case Store::u16:
            values[i] = modules::read_u16(data->bytes, i * size) - info.zero;
            break;
        }
    }
    return values;
}

bool write_curve(core::Module& module, const CurveInfo& info, const CurveValues& values) {
    if (values.size() < info.points) {
        return false;
    }
    // After all blocks up to this number, of which the last may be the one.
    auto place = std::find_if(module.data.rbegin(), module.data.rend(),
                              [&](const auto& block) { return block.index == info.block; });
    if (place == module.data.rend()) {
        const auto next =
            std::ranges::find_if(module.data, [&](const auto& b) { return b.index > info.block; });
        place = std::make_reverse_iterator(
            std::next(module.data.insert(next, {info.block, {}, std::nullopt, std::nullopt})));
        module.data_slots = std::max(module.data_slots, info.block + 1);
    }
    const auto size = value_size(info.store);
    auto& bytes = place->bytes;
    bytes.resize(std::max(bytes.size(), info.points * size));
    for (std::size_t i = 0; i < info.points; ++i) {
        const std::int32_t value = limited(info, values[i]);
        const auto stored = info.store == Store::f32
                                ? std::bit_cast<std::uint32_t>(static_cast<float>(value) / 32768.0F)
                                : static_cast<std::uint32_t>(value + info.zero);
        for (std::size_t byte = 0; byte < size; ++byte) {
            bytes[i * size + byte] = static_cast<std::byte>(stored >> 8 * byte & 0xFFU);
        }
    }
    return true;
}

bool draw_line(CurveValues& values, const CurveInfo& info, std::size_t first,
               std::int32_t first_value, std::size_t last, std::int32_t last_value) {
    if (first >= values.size() || last >= values.size()) {
        return false;
    }
    if (first > last) {
        std::swap(first, last);
        std::swap(first_value, last_value);
    }
    for (auto i = first + 1; i < last; ++i) {
        const double part = static_cast<double>(i - first) / static_cast<double>(last - first);
        const double value = first_value + (static_cast<double>(last_value) - first_value) * part;
        values[i] = static_cast<std::int32_t>(std::lround(value / info.step)) * info.step;
    }
    values[first] = first_value;
    values[last] = last_value;
    return true;
}

void edit_curve(CurveValues& values, const CurveInfo& info, CurveEdit edit) {
    switch (edit) {
    case CurveEdit::smooth: {
        const auto before = values;
        const auto count = before.size();
        for (std::size_t i = 0; i < count; ++i) {
            // The ends of a line stay, while a wave goes on at its beginning.
            if (!info.wave && (i == 0 || i + 1 == count)) {
                continue;
            }
            const auto sum = std::int64_t{before[(i + count - 1) % count]} +
                             std::int64_t{before[i]} * 2 + before[(i + 1) % count];
            values[i] = static_cast<std::int32_t>(std::lround(static_cast<double>(sum) / 4.0));
        }
        break;
    }
    case CurveEdit::upside_down:
        for (auto& value : values) {
            value = limited(info, info.max + info.min - value);
        }
        break;
    case CurveEdit::back_to_front:
        std::ranges::reverse(values);
        break;
    }
}

std::string curve_text(CurveInfo::Unit unit, std::int32_t value) {
    if (unit == Unit::number) {
        return std::format("{}", value);
    }
    const auto key = unit == Unit::note ? value : value >> 8;
    if (key < 0 || key >= static_cast<std::int32_t>(keys) - 1) {
        // Beyond the notes that have names.
        return unit == Unit::note ? std::format("{}", value)
                                  : std::format("{:.2f}", static_cast<double>(value) / semitone);
    }
    auto name = note_name(static_cast<std::uint8_t>(key + 1));
    const auto rest = unit == Unit::note ? 0 : value & (semitone - 1);
    return rest == 0 ? name : std::format("{} +{}", name, rest);
}

CurveValues curve_of_scale(const CurveInfo& info, std::uint32_t scale) {
    CurveValues values(info.points);
    for (std::size_t i = 0; i < values.size(); ++i) {
        values[i] = modules::nearest_in_scale(scale, static_cast<std::int32_t>(i)) * semitone;
    }
    return values;
}

std::uint32_t scale_of_curve(const CurveInfo& info, const CurveValues& values) {
    std::uint32_t scale = 0;
    for (std::size_t i = 0; i < std::min<std::size_t>(values.size(), 12); ++i) {
        if (values[i] == static_cast<std::int32_t>(i) * semitone) {
            scale |= 1U << i;
        }
    }
    return scale != 0 && curve_of_scale(info, scale) == values ? scale : 0;
}

} // namespace tracker::editor
