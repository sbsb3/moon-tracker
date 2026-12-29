#include "formats/xi_reader.h"

#include "formats/byte_reader.h"
#include "formats/sound.h"
#include "formats/xi_parts.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace tracker::formats {

namespace {

constexpr std::string_view signature = "Extended Instrument: ";
constexpr std::size_t max_points = 12;
constexpr std::uint16_t sunvox_version = 0x5050; ///< Has further settings and kinds of samples.

std::vector<XiEnvelope::Point> read_points(XiFields& fields) {
    std::vector<XiEnvelope::Point> points(max_points);
    for (auto& point : points) {
        point.tick = fields.u16();
        point.level = fields.u16();
    }
    return points;
}

void read_numbers(XiFields& fields, XiEnvelope& envelope) {
    envelope.sustain = fields.u8();
    envelope.loop_start = fields.u8();
    envelope.loop_end = fields.u8();
}

void read_flags(XiFields& fields, XiEnvelope& envelope) {
    const auto flags = fields.u8();
    envelope.on = (flags & 1U) != 0;
    envelope.sustained = (flags & 2U) != 0;
    envelope.looped = (flags & 4U) != 0;
}

/// Integers are stored as the difference from the value before.
void add_up(std::span<float> values, std::uint32_t bits) {
    // Multiples of the smallest step, which floats hold exactly.
    const float scale = bits == 8 ? 128.0F : 32768.0F;
    std::int32_t sum = 0;
    for (auto& value : values) {
        sum += static_cast<std::int32_t>(value * scale);
        sum = bits == 8 ? static_cast<std::int8_t>(sum) : static_cast<std::int16_t>(sum);
        value = static_cast<float>(sum) / scale;
    }
}

} // namespace

std::string read_xi_name(std::span<const std::byte> bytes) {
    std::string name;
    for (const auto byte : bytes) {
        const auto c = std::to_integer<unsigned char>(byte);
        if (c == 0) {
            break;
        }
        name += c >= 0x20 && c < 0x7F ? static_cast<char>(c) : '?';
    }
    name.erase(name.find_last_not_of(' ') + 1);
    return name;
}

void read_xi_settings(XiFields& fields, XiInstrument& instrument) {
    for (auto& sample : instrument.sample_of_note) {
        sample = fields.u8();
    }
    auto& volume = instrument.volume_envelope;
    auto& panning = instrument.panning_envelope;
    volume.points = read_points(fields);
    panning.points = read_points(fields);
    volume.points.resize(std::min<std::size_t>(fields.u8(), max_points));
    panning.points.resize(std::min<std::size_t>(fields.u8(), max_points));
    read_numbers(fields, volume);
    read_numbers(fields, panning);
    read_flags(fields, volume);
    read_flags(fields, panning);
    instrument.vibrato_type = fields.u8();
    instrument.vibrato_sweep = fields.u8();
    instrument.vibrato_depth = fields.u8();
    instrument.vibrato_rate = fields.u8();
    instrument.fadeout = fields.u16();
}

void read_xi_values(XiSample& sample, const XiSampleLayout& layout,
                    std::span<const std::byte> bytes) {
    const bool is_float = sample.bits == 32;
    const SoundEncoding encoding{.bytes = sample.bits / 8, .is_float = is_float};
    if (!layout.in_halves) {
        const std::size_t frame_size = std::size_t{encoding.bytes} * sample.channels;
        sample.values =
            decode_sound(bytes.first(bytes.size() / frame_size * frame_size), encoding, 1);
        if (!is_float) {
            add_up(sample.values, sample.bits);
        }
        return;
    }
    const std::size_t half = layout.size / (encoding.bytes * 2) * encoding.bytes;
    const auto left_bytes = bytes.first(std::min(half, bytes.size()));
    const auto right_bytes = bytes.subspan(left_bytes.size());
    auto left = decode_sound(left_bytes, encoding, 1);
    auto right = decode_sound(right_bytes.first(std::min(half, right_bytes.size())), encoding, 1);
    add_up(left, sample.bits);
    add_up(right, sample.bits);
    right.resize(left.size()); // It is silent if the file ends early.
    sample.values.reserve(left.size() * 2);
    for (std::size_t i = 0; i < left.size(); ++i) {
        sample.values.push_back(left[i]);
        sample.values.push_back(right[i]);
    }
}

XiSampleLayout read_xi_sample_header(std::span<const std::byte> header, bool from_sunvox,
                                     XiSample& sample) {
    XiFields fields(header);
    XiSampleLayout layout;
    layout.size = fields.u32();
    sample.loop_start = fields.u32();
    sample.loop_length = fields.u32();
    sample.volume = fields.u8();
    sample.finetune = fields.i8();
    const std::uint32_t type = fields.u8();
    sample.panning = fields.u8();
    sample.relative_note = fields.i8();
    layout.reserved = fields.u8();
    sample.name = fields.name();

    sample.looped = (type & 3U) != 0;
    sample.ping_pong = (type & 3U) == 2;
    if (from_sunvox) {
        const auto format = type >> 4U & 3U;
        layout.known = format <= 2;
        sample.bits = 8U << std::min(format, 2U);
        sample.channels = (type & 0x40U) != 0 ? 2 : 1;
    } else {
        sample.bits = (type & 0x10U) != 0 ? 16 : 8;
        sample.channels = (type & 0x20U) != 0 ? 2 : 1;
        layout.in_halves = sample.channels == 2;
    }
    const auto frame_size = sample.bits / 8 * sample.channels;
    sample.loop_start /= frame_size;
    sample.loop_length /= frame_size;
    return layout;
}

bool is_xi(std::span<const std::byte> file) {
    return file.size() >= signature.size() && is_chunk_id(file.first(signature.size()), signature);
}

XiResult read_xi(std::span<const std::byte> file) {
    constexpr std::size_t header_size = 298;
    if (!is_xi(file)) {
        return {{}, "this isn't an XI instrument"};
    }
    if (file.size() < header_size) {
        return {{}, "the XI instrument ends too early"};
    }
    ByteReader reader(file);
    static_cast<void>(reader.read_bytes(signature.size()));
    XiFields fields(*reader.read_bytes(header_size - signature.size()));
    XiInstrument instrument;
    instrument.name = fields.name();
    static_cast<void>(fields.u8()); // The end of the text, but some files have others here.
    for (int i = 0; i < 20; ++i) {
        static_cast<void>(fields.u8()); // The program that wrote it.
    }
    const bool from_sunvox = fields.u16() == sunvox_version;
    read_xi_settings(fields, instrument);
    std::array<std::uint8_t, 22> reserved{};
    for (auto& byte : reserved) {
        byte = fields.u8();
    }
    if (from_sunvox) {
        instrument.volume = reserved[0];
        instrument.finetune = static_cast<std::int8_t>(reserved[1]);
        // Then a panning that nothing uses.
        instrument.relative_note = static_cast<std::int8_t>(reserved[3]);
    }
    const std::size_t count = fields.u16();
    if (count > max_xi_samples) {
        return {{}, "the XI instrument has too many samples"};
    }

    // All headers come first, then all sounds.
    std::vector<XiSampleLayout> layouts;
    for (std::size_t i = 0; i < count; ++i) {
        const auto header = reader.read_bytes(xi_sample_header_size);
        if (!header) {
            return {{}, "the XI instrument ends too early"};
        }
        layouts.push_back(
            read_xi_sample_header(*header, from_sunvox, instrument.samples.emplace_back()));
    }
    for (std::size_t i = 0; i < layouts.size(); ++i) {
        const auto bytes =
            *reader.read_bytes(std::min<std::size_t>(layouts[i].size, reader.remaining()));
        if (layouts[i].known) {
            read_xi_values(instrument.samples[i], layouts[i], bytes);
        }
    }
    if (std::ranges::all_of(instrument.samples,
                            [](const XiSample& sample) { return sample.values.empty(); })) {
        return {{}, "the XI instrument has no sound"};
    }
    return {std::move(instrument), {}};
}

} // namespace tracker::formats
