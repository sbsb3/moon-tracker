#include "editor/instrument.h"

#include "formats/project_file.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>
#include <span>
#include <utility>

namespace tracker::editor {

namespace {

// Offsets in the instrument's block and in a sample's block of properties, as in
// modules/sampler.cpp.
constexpr std::size_t instrument_size = 400; ///< Without envelope levels; the points are enough.
constexpr std::size_t instrument_min_size = 248;
constexpr std::size_t instrument_name_at = 4;
constexpr std::size_t sample_count_at = 28;
constexpr std::size_t sample_of_note_at = 36;
constexpr std::size_t volume_points_at = 132;
constexpr std::size_t volume_point_count_at = 228;
constexpr std::size_t volume_sustain_at = 230; ///< Then the first and last point of the loop.
constexpr std::size_t volume_flags_at = 236;
constexpr std::size_t vibrato_at = 238; ///< Type, sweep, depth and rate.
constexpr std::size_t fadeout_at = 242;
constexpr std::size_t level_at = 244;
constexpr std::size_t instrument_finetune_at = 245;
constexpr std::size_t instrument_note_at = 247;
constexpr std::size_t volume_levels_at = 250;
constexpr std::size_t signature_at = 252; ///< In newer files, whose levels aren't used.
constexpr std::size_t version_at = 256;
constexpr std::uint32_t last_version_without_blocks = 4; ///< Later ones have a block per envelope.
constexpr std::size_t newer_sample_of_note_at = 260;
constexpr std::size_t newer_notes = 128;
constexpr std::size_t levels_end = 2298;
constexpr std::uint32_t newer_signature = 0x53414D50; ///< "PMAS".
constexpr std::uint32_t envelope_on = 1;
constexpr std::uint32_t envelope_sustained = 2;
constexpr std::uint32_t envelope_looped = 4;

// Offsets in an envelope's own block. The levels are finer there.
constexpr std::size_t block_controller_at = 2; ///< Counted from 0. Only in those for the effect.
constexpr std::size_t block_gain_at = 3;
constexpr std::size_t block_velocity_at = 4;
constexpr std::size_t block_point_count_at = 8;
constexpr std::size_t block_sustain_at = 10; ///< Then the first and last point of the loop.
constexpr std::size_t block_points_at = modules::Sampler::envelope_header;
constexpr std::int32_t stored_top = 32768; ///< The highest level.

constexpr double lowest_shown = 20.0; ///< Hz, in the picture of a spectrum.
constexpr double highest_shown = max_harmonic_frequency;

constexpr std::size_t sample_header_size = 44;
constexpr std::size_t sample_header_min_size = 17;
constexpr std::size_t length_at = 0;
constexpr std::size_t loop_start_at = 4;
constexpr std::size_t loop_length_at = 8;
constexpr std::size_t volume_at = 12;
constexpr std::size_t finetune_at = 13;
constexpr std::size_t type_at = 14;
constexpr std::size_t panning_at = 15;
constexpr std::size_t relative_note_at = 16;
constexpr std::size_t name_at = 18;
constexpr std::size_t name_size = 22; ///< Of instruments and samples.

constexpr std::uint32_t loop_mask = 0x03;
constexpr std::uint32_t format_mask = 0x30;
constexpr std::uint32_t stereo_flag = 0x40;
constexpr std::size_t max_samples = 256;

using Bytes = std::vector<std::byte>;

/// Bytes outside the block are 0.
std::uint32_t get(std::span<const std::byte> bytes, std::size_t offset, std::size_t size) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < size && offset + i < bytes.size(); ++i) {
        value |= std::to_integer<std::uint32_t>(bytes[offset + i]) << (8 * i);
    }
    return value;
}

std::int32_t get_i8(std::span<const std::byte> bytes, std::size_t offset) {
    return static_cast<std::int8_t>(static_cast<std::uint8_t>(get(bytes, offset, 1)));
}

void put(std::span<std::byte> bytes, std::size_t offset, std::uint32_t value, std::size_t size) {
    for (std::size_t i = 0; i < size; ++i) {
        bytes[offset + i] = static_cast<std::byte>(value >> (8 * i) & 0xFFU);
    }
}

void put(std::span<std::byte> bytes, std::size_t offset, std::int32_t value, std::size_t size) {
    put(bytes, offset, static_cast<std::uint32_t>(value), size);
}

const core::ModuleData* find(const core::Module& module, std::uint32_t index) {
    const auto found = std::ranges::find(module.data, index, &core::ModuleData::index);
    return found == module.data.end() ? nullptr : &*found;
}

core::ModuleData& find_or_add(core::Module& module, std::uint32_t index) {
    const auto found = std::ranges::find(module.data, index, &core::ModuleData::index);
    if (found != module.data.end()) {
        return *found;
    }
    module.data_slots = std::max(module.data_slots, index + 1);
    const auto place = std::ranges::upper_bound(module.data, index, {}, &core::ModuleData::index);
    return *module.data.insert(place, {index, {}, {}, {}});
}

std::size_t value_size(SampleFormat format) {
    return std::size_t{1} << static_cast<unsigned>(format);
}

std::int32_t to_integer(float value, float scale) {
    return static_cast<std::int32_t>(std::clamp(std::round(value * scale), -scale, scale - 1.0F));
}

Bytes to_bytes(const Sample& sample) {
    const auto size = value_size(sample.format);
    Bytes bytes(sample.values.size() * size);
    for (std::size_t i = 0; i < sample.values.size(); ++i) {
        const float value = sample.values[i];
        switch (sample.format) {
        case SampleFormat::int8:
            put(bytes, i * size, to_integer(value, 128.0F), size);
            break;
        case SampleFormat::int16:
            put(bytes, i * size, to_integer(value, 32768.0F), size);
            break;
        case SampleFormat::float32:
            put(bytes, i * size, std::bit_cast<std::uint32_t>(value), size);
            break;
        }
    }
    return bytes;
}

/// The place has to be empty.
void put_name(std::span<std::byte> bytes, std::size_t offset, std::string_view name) {
    std::ranges::copy(std::as_bytes(std::span(name.substr(0, name_size))),
                      bytes.begin() + static_cast<std::ptrdiff_t>(offset));
}

std::uint32_t block_number(EnvelopeKind kind) {
    return modules::Sampler::envelope_blocks + static_cast<std::uint32_t>(kind);
}

/// The block that counts instead of the instrument's envelope, or null.
const core::ModuleData* envelope_block(const core::Module& module, EnvelopeKind kind) {
    const auto* block = find(module, block_number(kind));
    return block != nullptr && block->bytes.size() >= block_points_at ? block : nullptr;
}

/// True if the engine takes the samples of the notes from the second map.
bool has_newer_map(std::span<const std::byte> instrument) {
    return instrument.size() >= newer_sample_of_note_at + newer_notes &&
           get(instrument, signature_at, 4) == newer_signature;
}

/// From a block's levels to ours, of which `top` is the highest.
std::int32_t round_level(std::uint32_t stored, std::int32_t top) {
    const auto step = stored_top / top;
    return std::min((static_cast<std::int32_t>(stored) + step / 2) / step, top);
}

std::vector<EnvelopePoint> default_points(EnvelopeKind kind) {
    if (kind == EnvelopeKind::volume) {
        return {{0, max_envelope_level}, {8, 0}};
    }
    return {{0, top_level(kind) / 2}, {64, top_level(kind) / 2}};
}

Envelope read_block(std::span<const std::byte> bytes, EnvelopeKind kind) {
    const auto flags = get(bytes, 0, 2);
    const auto count = std::min<std::size_t>(get(bytes, block_point_count_at, 2),
                                             (bytes.size() - block_points_at) / 4);
    Envelope envelope;
    envelope.top = top_level(kind);
    envelope.gain = static_cast<std::int32_t>(get(bytes, block_gain_at, 1));
    envelope.velocity_influence =
        std::min(static_cast<std::int32_t>(get(bytes, block_velocity_at, 1)), 100);
    if (is_for_effect(kind)) {
        envelope.controller = get(bytes, block_controller_at, 1) + 1;
    }
    envelope.on = (flags & envelope_on) != 0 && count > 0;
    envelope.sustained = (flags & envelope_sustained) != 0;
    envelope.looped = (flags & envelope_looped) != 0;
    for (std::size_t i = 0; i < count; ++i) {
        const auto tick = static_cast<std::int32_t>(get(bytes, block_points_at + i * 4, 2));
        if (i > 0 && tick < envelope.points.back().tick) {
            break; // The rest isn't played either.
        }
        envelope.points.push_back(
            {tick, round_level(get(bytes, block_points_at + i * 4 + 2, 2), envelope.top)});
    }
    if (envelope.points.empty()) {
        envelope.points = default_points(kind);
    }
    const auto point_at = [&](std::size_t place) {
        return std::min<std::size_t>(get(bytes, block_sustain_at + place * 2, 2),
                                     envelope.points.size() - 1);
    };
    envelope.sustain = point_at(0);
    envelope.loop_start = point_at(1);
    envelope.loop_end = point_at(2);
    return envelope;
}

void write_block(Bytes& bytes, EnvelopeKind kind, const Envelope& envelope) {
    const Bytes old = bytes;
    const auto old_count = std::min<std::size_t>(get(old, block_point_count_at, 2),
                                                 (old.size() - block_points_at) / 4);
    const auto& points = envelope.points;
    bytes.resize(block_points_at + points.size() * 4);
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto at = block_points_at + i * 4;
        auto level = static_cast<std::uint32_t>(points[i].level * (stored_top / envelope.top));
        // A point whose level wasn't changed keeps what our coarser ones can't show.
        for (std::size_t k = 0; k < old_count; ++k) {
            const auto old_at = block_points_at + k * 4;
            const bool same =
                old_count == points.size()
                    ? k == i
                    : static_cast<std::int32_t>(get(old, old_at, 2)) == points[i].tick;
            const auto stored = get(old, old_at + 2, 2);
            if (same && round_level(stored, envelope.top) == points[i].level) {
                level = stored;
                break;
            }
        }
        put(bytes, at, points[i].tick, 2);
        put(bytes, at + 2, level, 2);
    }
    // What is stored can be higher than what is played.
    if (std::min(get(old, block_velocity_at, 1), 100U) !=
        static_cast<std::uint32_t>(envelope.velocity_influence)) {
        put(bytes, block_velocity_at, std::clamp(envelope.velocity_influence, 0, 100), 1);
    }
    put(bytes, block_gain_at, std::clamp(envelope.gain, 0, 255), 1);
    if (is_for_effect(kind)) {
        put(bytes, block_controller_at,
            std::clamp(envelope.controller, 1U, Envelope::no_controller) - 1, 1);
    }
    put(bytes, block_point_count_at, static_cast<std::uint32_t>(points.size()), 2);
    std::size_t place = block_sustain_at;
    for (const auto number : {envelope.sustain, envelope.loop_start, envelope.loop_end}) {
        put(bytes, place, static_cast<std::uint32_t>(std::min(number, points.size() - 1)), 2);
        place += 2;
    }
    const auto kept = get(old, 0, 2) & ~(envelope_on | envelope_sustained | envelope_looped);
    put(bytes, 0,
        kept | (envelope.on ? envelope_on : 0U) | (envelope.sustained ? envelope_sustained : 0U) |
            (envelope.looped ? envelope_looped : 0U),
        2);
}

/// Gives an envelope a block of its own, with what it has been so far.
void add_block(core::Module& module, EnvelopeKind kind) {
    const auto envelope = read_envelope(module, kind);
    auto& bytes = find_or_add(module, block_number(kind)).bytes;
    bytes.assign(block_points_at, std::byte{0});
    write_block(bytes, kind, envelope);
}

/// The Sampler ignores the effect and has no pitch envelope as long as it plays an instrument as
/// SunVox 1.3b did. A block for an envelope ends that.
void play_as_newer(core::Module& module) {
    const auto* instrument = find(module, 0);
    if ((instrument != nullptr && get(instrument->bytes, signature_at, 4) == newer_signature) ||
        envelope_block(module, EnvelopeKind::volume) != nullptr ||
        envelope_block(module, EnvelopeKind::panning) != nullptr ||
        envelope_block(module, EnvelopeKind::pitch) != nullptr) {
        return;
    }
    add_block(module, EnvelopeKind::volume);
    add_block(module, EnvelopeKind::panning);
}

/// Those of the effect inside and of its envelopes.
bool is_effect_block(std::uint32_t index) {
    return index == modules::Sampler::effect_block ||
           (index >= modules::Sampler::effect_envelope_blocks &&
            index < modules::Sampler::effect_envelope_blocks + modules::Sampler::effect_envelopes);
}

Envelope from_xi(const formats::XiEnvelope& stored) {
    Envelope envelope;
    for (const auto& point : stored.points) {
        if (!envelope.points.empty() && point.tick < envelope.points.back().tick) {
            break; // As in read_envelope().
        }
        envelope.points.push_back(
            {point.tick, std::min(std::int32_t{point.level}, max_envelope_level)});
    }
    envelope.on = stored.on;
    envelope.sustained = stored.sustained;
    envelope.looped = stored.looped;
    envelope.sustain = stored.sustain;
    envelope.loop_start = stored.loop_start;
    envelope.loop_end = stored.loop_end;
    return envelope;
}

} // namespace

void make_instrument(core::Module& module) {
    const auto* existing = find(module, 0);
    if (existing != nullptr && existing->bytes.size() >= instrument_min_size) {
        return;
    }
    auto& bytes = find_or_add(module, 0).bytes;
    bytes.assign(instrument_size, std::byte{0});
    // Full volume until the note ends, then down to nothing in 8 ticks.
    put(bytes, volume_points_at + 2, 64U, 2);
    put(bytes, volume_points_at + 4, 8U, 2);
    put(bytes, volume_point_count_at, 2U, 1);
    put(bytes, volume_flags_at, 3U, 1);
    put(bytes, fadeout_at, 0U, 2);
    put(bytes, level_at, 64U, 1);
    // Played as SunVox 2 does, with the envelopes of this block.
    put(bytes, signature_at, newer_signature, 4);
    put(bytes, version_at, last_version_without_blocks, 4);
}

std::size_t sample_count(const core::Module& module) {
    const auto* instrument = find(module, 0);
    return instrument == nullptr
               ? 0
               : std::min<std::size_t>(get(instrument->bytes, sample_count_at, 2), max_samples);
}

std::optional<Sample> read_sample(const core::Module& module, std::size_t number) {
    if (number >= sample_count(module)) {
        return std::nullopt;
    }
    const auto index = static_cast<std::uint32_t>(number * 2 + 1);
    const auto* properties = find(module, index);
    const auto* sound = find(module, index + 1);
    if (properties == nullptr || sound == nullptr ||
        properties->bytes.size() < sample_header_min_size) {
        return std::nullopt;
    }
    const std::span<const std::byte> header = properties->bytes;
    const auto type = get(header, type_at, 1);
    const auto format = (type & format_mask) >> 4U;
    if (format > 2) {
        return std::nullopt;
    }
    Sample sample;
    sample.format = static_cast<SampleFormat>(format);
    sample.channels = (type & stereo_flag) != 0 ? 2 : 1;
    const auto size = value_size(sample.format);
    const auto frames = std::min<std::size_t>(get(header, length_at, 4),
                                              sound->bytes.size() / (size * sample.channels));
    if (frames == 0) {
        return std::nullopt;
    }
    sample.values.resize(frames * sample.channels);
    for (std::size_t i = 0; i < sample.values.size(); ++i) {
        const auto bits = get(sound->bytes, i * size, size);
        switch (sample.format) {
        case SampleFormat::int8:
            sample.values[i] = static_cast<float>(static_cast<std::int8_t>(bits)) / 128.0F;
            break;
        case SampleFormat::int16:
            sample.values[i] = static_cast<float>(static_cast<std::int16_t>(bits)) / 32768.0F;
            break;
        case SampleFormat::float32: {
            const auto value = std::bit_cast<float>(bits);
            sample.values[i] = std::isfinite(value) ? value : 0.0F;
            break;
        }
        }
    }
    auto& info = sample.info;
    info.frames = static_cast<std::uint32_t>(frames);
    info.loop = (type & 1U) != 0   ? LoopMode::forward
                : (type & 2U) != 0 ? LoopMode::ping_pong
                                   : LoopMode::off;
    info.loop_start = get(header, loop_start_at, 4);
    info.loop_length = get(header, loop_length_at, 4);
    info.volume = static_cast<std::int32_t>(get(header, volume_at, 1));
    info.finetune = get_i8(header, finetune_at);
    info.panning = static_cast<std::int32_t>(get(header, panning_at, 1));
    info.relative_note = get_i8(header, relative_note_at);
    return sample;
}

bool write_sample(core::Module& module, std::size_t number, const Sample& sample) {
    if (number > sample_count(module) || number >= max_samples || sample.frames() == 0 ||
        sample.frames() > 0x7FFFFFFFU) {
        return false;
    }
    make_instrument(module);
    if (number == sample_count(module)) {
        put(find_or_add(module, 0).bytes, sample_count_at, static_cast<std::uint32_t>(number + 1),
            2);
    }
    const auto index = static_cast<std::uint32_t>(number * 2 + 1);
    const auto frames = static_cast<std::uint32_t>(sample.frames());
    auto info = sample.info;
    info.loop_start = std::min(info.loop_start, frames);
    info.loop_length = std::min(info.loop_length, frames - info.loop_start);
    if (info.loop_length == 0) {
        info.loop = LoopMode::off;
    }
    auto& header = find_or_add(module, index).bytes;
    header.resize(std::max(header.size(), sample_header_size));
    put(header, length_at, frames, 4);
    put(header, loop_start_at, info.loop_start, 4);
    put(header, loop_length_at, info.loop_length, 4);
    put(header, volume_at, std::clamp(info.volume, 0, 64), 1);
    put(header, finetune_at, std::clamp(info.finetune, -128, 127), 1);
    put(header, panning_at, std::clamp(info.panning, 0, 255), 1);
    put(header, relative_note_at, std::clamp(info.relative_note, -128, 127), 1);
    const auto kept = get(header, type_at, 1) & ~(loop_mask | format_mask | stereo_flag);
    put(header, type_at,
        kept | static_cast<std::uint32_t>(info.loop) |
            static_cast<std::uint32_t>(sample.format) << 4U |
            (sample.channels == 2 ? stereo_flag : 0U),
        1);
    auto& sound = find_or_add(module, index + 1);
    sound.bytes = to_bytes(sample);
    sound.flags = 1U << static_cast<unsigned>(sample.format) | (sample.channels == 2 ? 8U : 0U);
    return true;
}

std::array<std::uint8_t, instrument_notes> samples_of_notes(const core::Module& module) {
    std::array<std::uint8_t, instrument_notes> samples{};
    if (const auto* instrument = find(module, 0)) {
        const auto map =
            has_newer_map(instrument->bytes) ? newer_sample_of_note_at : sample_of_note_at;
        for (std::size_t note = 0; note < samples.size(); ++note) {
            samples[note] = static_cast<std::uint8_t>(get(instrument->bytes, map + note, 1));
        }
    }
    return samples;
}

bool use_for_notes(core::Module& module, std::size_t number, std::size_t first, std::size_t last) {
    if (number >= sample_count(module) || first > last || last >= instrument_notes) {
        return false;
    }
    auto& instrument = find_or_add(module, 0).bytes;
    if (instrument.size() < sample_of_note_at + instrument_notes) {
        return false;
    }
    for (std::size_t note = first; note <= last; ++note) {
        put(instrument, sample_of_note_at + note, static_cast<std::uint32_t>(number), 1);
    }
    if (has_newer_map(instrument)) {
        const auto end = last + 1 == instrument_notes ? newer_notes : last + 1;
        for (std::size_t note = first; note < end; ++note) {
            put(instrument, newer_sample_of_note_at + note, static_cast<std::uint32_t>(number), 1);
        }
    }
    return true;
}

bool use_for_all_notes(core::Module& module, std::size_t number) {
    return use_for_notes(module, number, 0, instrument_notes - 1);
}

Envelope read_envelope(const core::Module& module, EnvelopeKind kind) {
    if (const auto* block = envelope_block(module, kind)) {
        return read_block(block->bytes, kind);
    }
    if (kind > EnvelopeKind::panning) {
        Envelope envelope;
        envelope.top = top_level(kind);
        envelope.points = default_points(kind);
        return envelope;
    }
    const auto* instrument = find(module, 0);
    const std::span<const std::byte> bytes =
        instrument == nullptr ? std::span<const std::byte>{} : instrument->bytes;
    const std::size_t part = kind == EnvelopeKind::panning ? 1 : 0;
    const auto count =
        std::min<std::size_t>(get(bytes, volume_point_count_at + part, 1), max_envelope_points);
    const auto flags = get(bytes, volume_flags_at + part, 1);
    Envelope envelope;
    envelope.on = (flags & envelope_on) != 0 && count > 0;
    envelope.sustained = (flags & envelope_sustained) != 0;
    envelope.looped = (flags & envelope_looped) != 0;
    for (std::size_t i = 0; i < count; ++i) {
        const auto at = volume_points_at + part * max_envelope_points * 4 + i * 4;
        const EnvelopePoint point{
            static_cast<std::int32_t>(get(bytes, at, 2)),
            std::min(static_cast<std::int32_t>(get(bytes, at + 2, 2)), max_envelope_level)};
        if (i > 0 && point.tick < envelope.points.back().tick) {
            break; // The rest isn't played either.
        }
        envelope.points.push_back(point);
    }
    if (count == 0) {
        envelope.points = default_points(kind);
    }
    const auto point_at = [&](std::size_t place) {
        return std::min<std::size_t>(get(bytes, volume_sustain_at + part * 3 + place, 1),
                                     envelope.points.size() - 1);
    };
    envelope.sustain = point_at(0);
    envelope.loop_start = point_at(1);
    envelope.loop_end = point_at(2);
    return envelope;
}

bool write_envelope(core::Module& module, EnvelopeKind kind, const Envelope& envelope) {
    const auto& points = envelope.points;
    const auto fits = [&](const EnvelopePoint& point) {
        return point.tick >= 0 && point.tick <= 0xFFFF && point.level >= 0 &&
               point.level <= envelope.top;
    };
    const auto* block = envelope_block(module, kind);
    // An envelope of a file can have more points, which can then be changed or removed.
    const std::size_t most =
        block == nullptr
            ? max_envelope_points
            : std::max(max_envelope_points, (block->bytes.size() - block_points_at) / 4);
    if (envelope.top != top_level(kind) || points.empty() || points.size() > most ||
        !std::ranges::all_of(points, fits) ||
        !std::ranges::is_sorted(points, {}, &EnvelopePoint::tick)) {
        return false;
    }
    if (block != nullptr) {
        write_block(find_or_add(module, block->index).bytes, kind, envelope);
        return true;
    }
    make_instrument(module);
    if (kind > EnvelopeKind::panning || envelope.gain != 100 || envelope.velocity_influence != 0) {
        play_as_newer(module);
        if (envelope_block(module, kind) == nullptr) {
            add_block(module, kind);
        }
        write_block(find_or_add(module, block_number(kind)).bytes, kind, envelope);
        return true;
    }
    const bool moved = read_envelope(module, kind).points != points;
    auto& bytes = find_or_add(module, 0).bytes;
    const std::size_t part = kind == EnvelopeKind::panning ? 1 : 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto at = volume_points_at + part * max_envelope_points * 4 + i * 4;
        put(bytes, at, points[i].tick, 2);
        put(bytes, at + 2, points[i].level, 2);
    }
    put(bytes, volume_point_count_at + part, static_cast<std::uint32_t>(points.size()), 1);
    const auto put_number = [&](std::size_t place, std::size_t number) {
        put(bytes, volume_sustain_at + part * 3 + place,
            static_cast<std::uint32_t>(std::min(number, points.size() - 1)), 1);
    };
    put_number(0, envelope.sustain);
    put_number(1, envelope.loop_start);
    put_number(2, envelope.loop_end);
    const auto kept = get(bytes, volume_flags_at + part, 1) &
                      ~(envelope_on | envelope_sustained | envelope_looped);
    put(bytes, volume_flags_at + part,
        kept | (envelope.on ? envelope_on : 0U) | (envelope.sustained ? envelope_sustained : 0U) |
            (envelope.looped ? envelope_looped : 0U),
        1);

    // Old files are played by their levels, which have to follow the points.
    if (moved && bytes.size() >= levels_end && get(bytes, signature_at, 4) != newer_signature) {
        constexpr auto stored = modules::Sampler::stored_ticks;
        if (static_cast<std::size_t>(points.back().tick) < stored) {
            auto levels = modules::Sampler::envelope_levels(points);
            levels.resize(stored);
            for (std::size_t i = 0; i < stored; ++i) {
                put(bytes, volume_levels_at + (part * stored + i) * 2, std::uint32_t{levels[i]}, 2);
            }
        } else {
            put(bytes, signature_at, newer_signature, 4); // Too long for them.
        }
    }
    return true;
}

bool can_be_effect(const modules::Descriptor& descriptor) {
    return descriptor.category != modules::Category::synth && descriptor.audio_inputs != 0 &&
           descriptor.audio_outputs != 0;
}

std::span<const std::byte> effect_file(const core::Module& module) {
    const auto* file = find(module, modules::Sampler::effect_block);
    return file == nullptr ? std::span<const std::byte>{} : file->bytes;
}

std::optional<core::Module> read_effect(const core::Module& module) {
    const auto file = effect_file(module);
    return file.empty() ? std::nullopt : formats::read_module(file, 0).value;
}

std::string write_effect(core::Module& module, const core::Module& effect) {
    auto written = formats::write_module(effect);
    if (!written.error.empty()) {
        return written.error;
    }
    const auto before = read_effect(module);
    const bool another = !before || before->type != effect.type;
    if (another) {
        remove_effect(module);
    }
    find_or_add(module, modules::Sampler::effect_block).bytes = std::move(written.bytes);
    make_instrument(module);
    play_as_newer(module);
    if (another) {
        auto envelope = read_envelope(module, EnvelopeKind::effect_1);
        envelope.on = true;
        static_cast<void>(write_envelope(module, EnvelopeKind::effect_1, envelope));
    }
    return {};
}

bool remove_effect(core::Module& module) {
    return std::erase_if(module.data, [](const core::ModuleData& data) {
               return is_effect_block(data.index);
           }) != 0;
}

bool uses_effect(const core::Module& module) {
    for (auto kind = static_cast<std::size_t>(EnvelopeKind::effect_1); kind < envelope_kinds;
         ++kind) {
        if (read_envelope(module, static_cast<EnvelopeKind>(kind)).on) {
            return true;
        }
    }
    return false;
}

std::optional<std::size_t> insert_point(Envelope& envelope, EnvelopePoint point) {
    auto& points = envelope.points;
    point.tick = std::clamp(point.tick, 0, max_envelope_tick);
    point.level = std::clamp(point.level, 0, envelope.top);
    if (points.size() >= max_envelope_points ||
        std::ranges::find(points, point.tick, &EnvelopePoint::tick) != points.end()) {
        return std::nullopt;
    }
    const auto place = std::ranges::upper_bound(points, point.tick, {}, &EnvelopePoint::tick);
    const auto number = static_cast<std::size_t>(place - points.begin());
    points.insert(place, point);
    for (auto* used : {&envelope.sustain, &envelope.loop_start, &envelope.loop_end}) {
        if (*used >= number) {
            ++*used;
        }
    }
    return number;
}

std::optional<std::size_t> insert_point_after(Envelope& envelope, std::size_t number) {
    const auto& points = envelope.points;
    if (number >= points.size()) {
        return std::nullopt;
    }
    const auto point = points[number];
    if (number + 1 == points.size()) {
        constexpr std::int32_t distance = 8;
        return insert_point(envelope, {point.tick + distance, point.level});
    }
    const auto next = points[number + 1];
    return insert_point(envelope, {(point.tick + next.tick) / 2, (point.level + next.level) / 2});
}

bool remove_point(Envelope& envelope, std::size_t number) {
    auto& points = envelope.points;
    if (points.size() <= 2 || number >= points.size()) {
        return false;
    }
    points.erase(points.begin() + static_cast<std::ptrdiff_t>(number));
    if (number == 0) {
        points.front().tick = 0; // Nothing sounds before the first point.
    }
    for (auto* used : {&envelope.sustain, &envelope.loop_start, &envelope.loop_end}) {
        if (*used > number || *used == points.size()) {
            --*used;
        }
    }
    return true;
}

std::pair<std::int32_t, std::int32_t> point_range(const Envelope& envelope, std::size_t number) {
    const auto& points = envelope.points;
    if (number == 0 || number >= points.size()) {
        return {0, 0};
    }
    const auto tick = points[number].tick;
    // A file can have several points in one tick, or later ones than we offer.
    const auto first = std::min(points[number - 1].tick + 1, tick);
    const auto last = number + 1 == points.size() ? max_envelope_tick : points[number + 1].tick - 1;
    return {first, std::max(last, tick)};
}

void move_point(Envelope& envelope, std::size_t number, EnvelopePoint to) {
    if (number < envelope.points.size()) {
        const auto [first, last] = point_range(envelope, number);
        envelope.points[number] = {std::clamp(to.tick, first, last),
                                   std::clamp(to.level, 0, envelope.top)};
    }
}

void set_loop_start(Envelope& envelope, std::size_t number) {
    envelope.loop_start = number;
    envelope.loop_end = std::max(envelope.loop_end, number);
}

void set_loop_end(Envelope& envelope, std::size_t number) {
    envelope.loop_end = number;
    envelope.loop_start = std::min(envelope.loop_start, number);
}

InstrumentSettings read_instrument_settings(const core::Module& module) {
    const auto* instrument = find(module, 0);
    if (instrument == nullptr) {
        return {};
    }
    const std::span<const std::byte> bytes = instrument->bytes;
    const auto number = [&](std::size_t offset, std::size_t size) {
        return static_cast<std::int32_t>(get(bytes, offset, size));
    };
    return {
        .volume = std::min(number(level_at, 1), 64),
        .finetune = get_i8(bytes, instrument_finetune_at),
        .relative_note = get_i8(bytes, instrument_note_at),
        .fadeout = number(fadeout_at, 2),
        .vibrato_type = number(vibrato_at, 1) & 3,
        .vibrato_sweep = number(vibrato_at + 1, 1),
        .vibrato_depth = number(vibrato_at + 2, 1),
        .vibrato_rate = number(vibrato_at + 3, 1),
    };
}

void write_instrument_settings(core::Module& module, const InstrumentSettings& settings) {
    make_instrument(module);
    auto& bytes = find_or_add(module, 0).bytes;
    put(bytes, level_at, std::clamp(settings.volume, 0, 64), 1);
    put(bytes, instrument_finetune_at, std::clamp(settings.finetune, -128, 127), 1);
    put(bytes, instrument_note_at, std::clamp(settings.relative_note, -128, 127), 1);
    put(bytes, fadeout_at, std::clamp(settings.fadeout, 0, 0xFFFF), 2);
    put(bytes, vibrato_at, std::clamp(settings.vibrato_type, 0, 3), 1);
    put(bytes, vibrato_at + 1, std::clamp(settings.vibrato_sweep, 0, 255), 1);
    put(bytes, vibrato_at + 2, std::clamp(settings.vibrato_depth, 0, 255), 1);
    put(bytes, vibrato_at + 3, std::clamp(settings.vibrato_rate, 0, 255), 1);
}

Sample sample_from_sound(formats::Sound sound) {
    // The engine plays 535232 frames per second for note 0 of its highest octave, 120 semitones
    // above the lowest; see modules/frequency.cpp.
    constexpr double top_rate = 535232.0;
    constexpr double top_note = 120.0;
    constexpr double root_note = 60.0; // C5.
    Sample sample;
    const double note =
        top_note - 12.0 * std::log2(top_rate / static_cast<double>(sound.sample_rate));
    const double offset = std::clamp(note - root_note, -127.0, 127.0);
    sample.info.relative_note = static_cast<std::int32_t>(std::floor(offset));
    sample.info.finetune =
        static_cast<std::int32_t>(std::lround((offset - std::floor(offset)) * 128.0));
    if (sample.info.finetune == 128) {
        sample.info.finetune = 0;
        ++sample.info.relative_note;
    }
    sample.info.frames = static_cast<std::uint32_t>(sound.frames());
    sample.format = sound.fits_16_bits ? SampleFormat::int16 : SampleFormat::float32;
    sample.channels = sound.channels;
    sample.values = std::move(sound.values);
    return sample;
}

bool store_recording(core::Module& module, const modules::SoundFormat& format,
                     std::vector<float> values) {
    constexpr float loudest = 65536.0F; // As in modules/sampler.cpp.
    for (auto& value : values) {
        value = std::isfinite(value) ? std::clamp(value, -loudest, loudest) : 0.0F;
    }
    if (!write_sample(module, 0,
                      sample_from_sound({.sample_rate = format.sample_rate,
                                         .channels = format.channels,
                                         .fits_16_bits = format.as_16_bits,
                                         .values = std::move(values)}))) {
        return false;
    }
    // The recording is over, also if the song says otherwise.
    constexpr std::size_t record_at = 7; // Controller 8 of SunVox.
    if (module.controllers.size() > record_at) {
        module.controllers[record_at] = modules::Sampler::stopped;
    }
    return true;
}

void write_instrument(core::Module& module, const formats::XiInstrument& instrument) {
    // The blocks after those of the samples hold options, which stay.
    const auto old_blocks = std::max<std::size_t>(sample_count(module), instrument.samples.size());
    std::erase_if(module.data, [&](const core::ModuleData& data) {
        return data.index <= old_blocks * 2 ||
               (data.index >= modules::Sampler::envelope_blocks &&
                data.index < modules::Sampler::effect_envelope_blocks) ||
               is_effect_block(data.index);
    });
    make_instrument(module);
    auto& bytes = find_or_add(module, 0).bytes;
    put_name(bytes, instrument_name_at, instrument.name);
    // Without points, an envelope is off.
    put(bytes, volume_point_count_at, 0U, 1);
    put(bytes, volume_flags_at, 0U, 1);
    put(bytes, sample_count_at, static_cast<std::uint32_t>(instrument.samples.size()), 2);
    for (std::size_t note = 0; note < instrument_notes; ++note) {
        put(bytes, sample_of_note_at + note, std::uint32_t{instrument.sample_of_note[note]}, 1);
    }
    for (std::size_t note = 0; note < newer_notes; ++note) {
        put(bytes, newer_sample_of_note_at + note,
            std::uint32_t{instrument.sample_of_note[std::min(note, instrument_notes - 1)]}, 1);
    }
    static_cast<void>(
        write_envelope(module, EnvelopeKind::volume, from_xi(instrument.volume_envelope)));
    static_cast<void>(
        write_envelope(module, EnvelopeKind::panning, from_xi(instrument.panning_envelope)));
    write_instrument_settings(module, {.finetune = instrument.finetune,
                                       .relative_note = instrument.relative_note,
                                       .fadeout = instrument.fadeout,
                                       .vibrato_type = instrument.vibrato_type & 3,
                                       .vibrato_sweep = instrument.vibrato_sweep,
                                       .vibrato_depth = instrument.vibrato_depth,
                                       .vibrato_rate = instrument.vibrato_rate});
    for (std::size_t i = 0; i < instrument.samples.size(); ++i) {
        const auto& stored = instrument.samples[i];
        if (stored.values.empty()) {
            continue; // Its place stays, so that the others keep their numbers.
        }
        Sample sample;
        sample.info.loop = !stored.looped     ? LoopMode::off
                           : stored.ping_pong ? LoopMode::ping_pong
                                              : LoopMode::forward;
        sample.info.loop_start = stored.loop_start;
        sample.info.loop_length = stored.loop_length;
        sample.info.finetune = stored.finetune;
        sample.info.panning = stored.panning;
        sample.info.relative_note = stored.relative_note;
        sample.format = stored.bits == 8    ? SampleFormat::int8
                        : stored.bits == 16 ? SampleFormat::int16
                                            : SampleFormat::float32;
        sample.channels = stored.channels;
        sample.values = stored.values;
        static_cast<void>(write_sample(module, i, sample));
        put_name(find_or_add(module, static_cast<std::uint32_t>(i * 2 + 1)).bytes, name_at,
                 stored.name);
    }
}

bool edit_sample(Sample& sample, SampleEdit edit, std::size_t first, std::size_t end) {
    const auto frames = sample.frames();
    end = std::min(end, frames);
    if (first >= end) {
        return false;
    }
    const std::size_t channels = sample.channels;
    const auto part = std::span(sample.values).subspan(first * channels, (end - first) * channels);
    const auto position = [&](std::size_t frame) {
        return sample.values.begin() + static_cast<std::ptrdiff_t>(frame * channels);
    };
    /// Moves the loop's ends to where their frames are now.
    const auto move_loop = [&](auto moved) {
        const std::size_t loop_start = std::min<std::size_t>(sample.info.loop_start, frames);
        const std::size_t loop_end = std::min<std::size_t>(
            std::size_t{sample.info.loop_start} + sample.info.loop_length, frames);
        const std::size_t start = moved(loop_start);
        const std::size_t stop = std::max(moved(loop_end), start);
        sample.info.loop_start = static_cast<std::uint32_t>(start);
        sample.info.loop_length = static_cast<std::uint32_t>(stop - start);
        if (stop == start) {
            sample.info.loop = LoopMode::off;
        }
    };
    const auto fade = [&](bool in) {
        const auto length = static_cast<float>(end - first);
        for (std::size_t i = 0; i < part.size(); ++i) {
            const float level = static_cast<float>(i / channels) / length;
            part[i] *= in ? level : 1.0F - level;
        }
    };
    switch (edit) {
    case SampleEdit::crop:
        if (first == 0 && end == frames) {
            return false;
        }
        move_loop([&](std::size_t frame) { return std::clamp(frame, first, end) - first; });
        sample.values = std::vector<float>(position(first), position(end));
        break;
    case SampleEdit::cut:
        if (first == 0 && end == frames) {
            return false; // A sample can't be empty.
        }
        move_loop([&](std::size_t frame) {
            return frame <= first ? frame : (frame < end ? first : frame - (end - first));
        });
        sample.values.erase(position(first), position(end));
        break;
    case SampleEdit::silence:
        std::ranges::fill(part, 0.0F);
        break;
    case SampleEdit::reverse:
        for (std::size_t a = first, b = end - 1; a < b; ++a, --b) {
            std::swap_ranges(position(a), position(a + 1), position(b));
        }
        break;
    case SampleEdit::normalize: {
        float peak = 0.0F;
        for (const float value : part) {
            peak = std::max(peak, std::fabs(value));
        }
        if (peak == 0.0F) {
            return false;
        }
        for (float& value : part) {
            value /= peak;
        }
        break;
    }
    case SampleEdit::fade_in:
        fade(true);
        break;
    case SampleEdit::fade_out:
        fade(false);
        break;
    }
    sample.info.frames = static_cast<std::uint32_t>(sample.frames());
    return true;
}

Harmonics read_harmonics(const core::Module& module) {
    const std::array blocks{find(module, 0), find(module, 1), find(module, 2), find(module, 3)};
    Harmonics harmonics;
    if (std::ranges::all_of(
            blocks, [](const auto* data) { return data == nullptr || data->bytes.empty(); })) {
        harmonics[0] = {1098, 255, 3, 0}; // What the module plays then.
        return harmonics;
    }
    const auto value = [&](std::size_t block, std::size_t offset, std::size_t size) {
        return blocks[block] == nullptr
                   ? 0
                   : static_cast<std::int32_t>(get(blocks[block]->bytes, offset, size));
    };
    for (std::size_t i = 0; i < harmonic_count; ++i) {
        harmonics[i] = {value(0, i * 2, 2), value(1, i, 1), value(2, i, 1), value(3, i, 1)};
    }
    return harmonics;
}

void write_harmonics(core::Module& module, const Harmonics& harmonics) {
    for (std::uint32_t block = 0; block < 4; ++block) {
        const std::size_t size = block == 0 ? 2 : 1;
        auto& bytes = find_or_add(module, block).bytes;
        bytes.resize(std::max(bytes.size(), harmonic_count * size));
        for (std::size_t i = 0; i < harmonic_count; ++i) {
            const auto& harmonic = harmonics[i];
            const std::array values{std::clamp(harmonic.frequency, 0, max_harmonic_frequency),
                                    std::clamp(harmonic.volume, 0, max_harmonic_level),
                                    std::clamp(harmonic.width, 0, max_harmonic_level),
                                    std::clamp(harmonic.shape, 0, 255)};
            put(bytes, i * size, values[block], size);
        }
    }
}

std::optional<std::size_t> add_harmonic(Harmonics& harmonics, std::int32_t frequency,
                                        std::int32_t volume, std::size_t like) {
    const auto place = std::ranges::find(harmonics, 0, &Harmonic::volume);
    if (place == harmonics.end() || like >= harmonics.size()) {
        return std::nullopt;
    }
    const auto [width, shape] = std::pair{harmonics[like].width, harmonics[like].shape};
    *place = {std::clamp(frequency, 0, max_harmonic_frequency),
              std::clamp(volume, 1, max_harmonic_level), width, shape};
    return static_cast<std::size_t>(place - harmonics.begin());
}

std::int32_t width_reaching(const Harmonic& harmonic, std::int32_t frequency) {
    // See the module: to each side, a harmonic takes (width + 1) / 512 of a 16th of all places.
    constexpr double unit = 44100.0 / 16 / 512;
    const double distance = std::abs(static_cast<double>(frequency) - harmonic.frequency);
    return std::clamp(static_cast<std::int32_t>(std::lround(distance / unit)) - 1, 0,
                      max_harmonic_level);
}

double place_of_frequency(double frequency) {
    return std::log(std::clamp(frequency, lowest_shown, highest_shown) / lowest_shown) /
           std::log(highest_shown / lowest_shown);
}

std::int32_t frequency_at_place(double place) {
    return static_cast<std::int32_t>(std::lround(
        lowest_shown * std::pow(highest_shown / lowest_shown, std::clamp(place, 0.0, 1.0))));
}

std::vector<std::int32_t> draw_spectrum(std::span<const Harmonic> harmonics, std::size_t columns) {
    // More than the usual 8192, so that low harmonics don't look like blocks.
    constexpr std::uint32_t size = 32768;
    const auto levels = modules::SpectraVoice::spectrum(harmonics, size);
    std::vector<std::int32_t> result(columns);
    if (columns == 0) {
        return result;
    }
    const auto column_of = [&](double bin) {
        const double place = place_of_frequency(bin * 44100.0 / size);
        return std::min(static_cast<std::size_t>(place * static_cast<double>(columns)),
                        columns - 1);
    };
    for (std::size_t i = 0; i < levels.size(); ++i) {
        if (levels[i] == 0) {
            continue;
        }
        const auto last = column_of(static_cast<double>(i) + 0.5);
        for (auto column = column_of(static_cast<double>(i) - 0.5); column <= last; ++column) {
            result[column] = std::max(result[column], levels[i]);
        }
    }
    return result;
}

} // namespace tracker::editor
