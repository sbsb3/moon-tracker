// Ported from the SunVox 1.3b engine, psynth/psynths_sampler.cpp.
// Copyright (C) 2002 - 2008 Alex Zolotov <nightradio@gmail.com>
// BSD-3-Clause; see THIRD_PARTY_NOTICES.md for the notice and PROVENANCE.md for the changes.
//
// Later settings are written from what SunVox 2.1.4d does; see docs/sampler.md.

#include "modules/sampler.h"

#include "formats/project_file.h"
#include "modules/dsp.h"
#include "modules/frequency.h"
#include "modules/random.h"
#include "modules/registry.h"
#include "modules/sine_table.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <format>
#include <iterator>

namespace tracker::modules {

namespace {

/// Byte offsets in the instrument's block, which holds an XM instrument header and more.
namespace instrument_offset {
constexpr std::size_t sample_count = 28;
constexpr std::size_t sample_of_note = 36;
constexpr std::size_t volume_points = 132; ///< 12 pairs of a tick and a level up to 64.
constexpr std::size_t panning_points = 180;
constexpr std::size_t volume_point_count = 228;
constexpr std::size_t panning_point_count = 229;
constexpr std::size_t volume_sustain = 230; ///< Then the first and last point of the loop.
constexpr std::size_t panning_sustain = 233;
constexpr std::size_t volume_flags = 236;
constexpr std::size_t panning_flags = 237;
constexpr std::size_t vibrato = 238; ///< Type, sweep, depth and rate.
constexpr std::size_t fadeout = 242;
constexpr std::size_t volume = 244;
constexpr std::size_t finetune = 245;
constexpr std::size_t relative_note = 247;
constexpr std::size_t header_end = 248;
constexpr std::size_t volume_levels = 250; ///< The envelopes, tick by tick.
constexpr std::size_t signature = 252;     ///< In newer files, instead of the levels.
constexpr std::size_t newer_sample_of_note = 260;
constexpr std::size_t newer_map_end = 388;
constexpr std::size_t panning_levels = 1274;
constexpr std::size_t levels_end = 2298;
} // namespace instrument_offset

/// Byte offsets in a sample's block of properties.
namespace sample_offset {
constexpr std::size_t length = 0;
constexpr std::size_t loop_start = 4;
constexpr std::size_t loop_length = 8;
constexpr std::size_t volume = 12;
constexpr std::size_t finetune = 13;
constexpr std::size_t type = 14;
constexpr std::size_t panning = 15;
constexpr std::size_t relative_note = 16;
constexpr std::size_t header_end = 17;
} // namespace sample_offset

/// Byte offsets in an envelope's own block.
namespace envelope_offset {
constexpr std::size_t flags = 0;
constexpr std::size_t controller = 2; ///< Of the effect; only in its envelopes.
constexpr std::size_t gain = 3;
constexpr std::size_t velocity_influence = 4;
constexpr std::size_t point_count = 8;
constexpr std::size_t sustain = 10;
constexpr std::size_t loop_start = 12;
constexpr std::size_t loop_end = 14;
} // namespace envelope_offset

constexpr std::size_t old_notes = 96;          ///< In the first map from notes to samples.
constexpr std::int32_t loop_until_release = 4; ///< In a sample's type; from later versions.
constexpr std::int32_t sustained_flag = 2;
constexpr std::int32_t looped_flag = 4;

constexpr std::int32_t top_level = 32768;
constexpr std::int32_t old_top_level = 1024;
constexpr std::int32_t old_level_shift = 5; ///< From one to the other.
constexpr std::int32_t middle_level = top_level / 2;
constexpr std::int32_t full_fade = 65536;
constexpr std::int32_t full_level = 32768;    ///< Of the short fades that avoid clicks.
constexpr std::int32_t infinite_time = 32768; ///< Of the attack and the release.
constexpr std::uint64_t glide_steps = 8;      ///< Of the pitch in a tick.
constexpr std::uint64_t first_tick = std::uint64_t{1} << 62U; ///< Later than any tick can be.
constexpr std::int64_t one = 65536; ///< A frame, in units of the position.
constexpr float max_sample = 65536.0F;
constexpr float full_threshold = 10000.0F;
/// How many bytes the copies of an effect's data may take up. A song can be among them.
constexpr std::size_t max_effect_data = std::size_t{1} << 28U;

/// What a value of an envelope means for a controller of the effect: a share of its range, also for
/// switches and lists, which take values as they are elsewhere.
constexpr std::int32_t in_range(const ControllerInfo& info, std::int32_t value) {
    return static_cast<std::int32_t>(info.min +
                                     (std::int64_t{info.max} - info.min) * value / automation_max);
}

/// A part of a glide, as SunVox rounds it, also on the way down.
constexpr std::int32_t rounded_down(std::int32_t eighths) { return eighths >> 3; }

constexpr std::int64_t whole(std::int64_t position) { return position >> 16; }

/// The new blocks have their signature in the instrument.
bool is_newer(std::span<const std::byte> instrument) {
    constexpr std::array newer{std::byte{'P'}, std::byte{'M'}, std::byte{'A'}, std::byte{'S'}};
    return instrument.size() >= instrument_offset::signature + newer.size() &&
           std::equal(newer.begin(), newer.end(),
                      instrument.begin() + instrument_offset::signature);
}

constexpr ControllerInfo option(std::string_view id, std::string_view name, std::uint8_t number,
                                std::uint8_t byte) {
    return {.id = id,
            .name = name,
            .unit = "off/on",
            .max = 1,
            .scaling = Scaling::numeric,
            .sunvox_number = number,
            .option = {.block = Sampler::options_block, .byte = byte, .bit = 0, .count = 1}};
}

} // namespace

constinit const std::array<ControllerInfo, Sampler::controller_count> Sampler::controller_info{{
    {"volume", "Volume", "", 0, 512, 256, Scaling::level, Scope::module, 1},
    {"panning", "Panning", "", 0, 256, 128, Scaling::level, Scope::voice, 2},
    {"interpolation", "Sample interpolation", "off/linear/spline", 0, 2, 1, Scaling::numeric,
     Scope::module, 3},
    {"volume_interpolation", "Volume interpolation", "off/linear", 0, 1, 1, Scaling::numeric,
     Scope::module, 4},
    {.id = "polyphony",
     .name = "Polyphony",
     .unit = "voices",
     .min = 1,
     .max = 32,
     .initial = 8,
     .scaling = Scaling::numeric,
     .sunvox_number = 5,
     .prepare_block = effect_block},
    {"record_threshold", "Record threshold", "", 0, 10000, 4, Scaling::level, Scope::module, 6},
    {"tick_length", "Tick length", "/128", 0, 2048, 128, Scaling::level, Scope::module, 7},
    {"record", "Record", "off/pause/on", 0, 2, 0, Scaling::numeric, Scope::module, 8},
    {"reverse", "Reverse", "off/on", 0, 1, 0, Scaling::numeric, Scope::voice, 9},
    {"attack", "Attack", "", 0, infinite_time, 0, Scaling::level, Scope::module, 10},
    {"release", "Release", "", 0, infinite_time, infinite_time, Scaling::level, Scope::module, 11},
    option("ignore_velocity", "Ignore velocity", 0x7A, 5),
    option("exact_pitch", "Exact pitch", 0x79, 6),
    option("record_on_play", "Record when the song starts", 0x7F, 0),
    option("record_until_stop", "End recording when the song stops", 0x7B, 4),
    option("record_mono", "Record in mono", 0x7E, 1),
    option("record_reduced", "Record at half the sample rate", 0x7D, 2),
    option("record_16_bits", "Record in 16 bits", 0x7C, 3),
    old_behaviour(old_block, "old_voices", "Voice order as before 2.1.3", 0),
}};

std::vector<std::uint16_t> Sampler::envelope_levels(std::span<const EnvelopePoint> points) {
    std::vector<std::uint16_t> levels;
    std::int32_t latest = 0;
    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        const auto [from, first] = points[i];
        const auto [to, last] = points[i + 1];
        if (to < latest) {
            break;
        }
        latest = to;
        levels.resize(std::max(levels.size(), static_cast<std::size_t>(to) + 1U));
        std::int32_t level = first * 1024;
        const std::int32_t step = to == from ? 0 : (last - first) * 1024 / (to - from);
        for (std::int32_t tick = from; tick < to; ++tick) {
            levels[static_cast<std::size_t>(tick)] = static_cast<std::uint16_t>(level >> 6);
            level += step;
        }
        levels[static_cast<std::size_t>(to)] = static_cast<std::uint16_t>(last * 16);
    }
    return levels;
}

std::vector<std::uint16_t> Sampler::fine_envelope_levels(std::span<const EnvelopePoint> points) {
    std::vector<std::uint16_t> levels(static_cast<std::size_t>(points.back().tick) + 1,
                                      static_cast<std::uint16_t>(points.front().level));
    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        const auto [from, first] = points[i];
        const auto [to, last] = points[i + 1];
        const std::int32_t step = to == from ? 0 : (last - first) * 32768 / (to - from);
        for (std::int32_t tick = from; tick < to; ++tick) {
            levels[static_cast<std::size_t>(tick)] =
                static_cast<std::uint16_t>(first + ((tick - from) * step >> 15));
        }
        levels[static_cast<std::size_t>(to)] = static_cast<std::uint16_t>(last);
    }
    return levels;
}

void Sampler::read_envelope(Envelope& envelope, std::span<const std::byte> instrument,
                            bool for_panning) {
    namespace at = instrument_offset;
    const std::size_t points = for_panning ? at::panning_points : at::volume_points;
    const std::size_t sustain = for_panning ? at::panning_sustain : at::volume_sustain;
    const auto count =
        std::min(static_cast<std::size_t>(read_u8(
                     instrument, for_panning ? at::panning_point_count : at::volume_point_count)),
                 max_envelope_points);
    const auto flags = read_u8(instrument, for_panning ? at::panning_flags : at::volume_flags);
    const auto tick_of = [&](std::size_t point) {
        return read_u16(instrument, points + std::min(point, max_envelope_points - 1) * 4);
    };
    const auto level_of = [&](std::size_t point) {
        return std::min(read_u16(instrument, points + point * 4 + 2), 64);
    };
    const auto tick_at = [&](std::size_t offset) {
        return static_cast<std::uint32_t>(
            tick_of(static_cast<std::size_t>(read_u8(instrument, offset))));
    };
    envelope = {};
    envelope.on = (flags & 1) != 0 && count > 0;
    envelope.sustained = (flags & 2) != 0;
    envelope.looped = (flags & 4) != 0;
    if (!envelope.on) {
        return;
    }
    envelope.sustain = tick_at(sustain);
    envelope.loop_start = tick_at(sustain + 1);
    envelope.loop_end = tick_at(sustain + 2);
    envelope.end = static_cast<std::uint32_t>(tick_of(count - 1));

    constexpr auto scale = static_cast<std::uint16_t>(top_level / old_top_level);
    if (instrument.size() >= at::levels_end && !is_newer(instrument)) {
        // Some songs have levels that differ slightly from what their points give. The original
        // plays the levels.
        const std::size_t levels = for_panning ? at::panning_levels : at::volume_levels;
        for (std::size_t i = 0; i < stored_ticks; ++i) {
            envelope.levels.push_back(static_cast<std::uint16_t>(
                std::min(read_u16(instrument, levels + i * 2), old_top_level) * scale));
        }
        return;
    }
    std::vector<EnvelopePoint> all;
    for (std::size_t i = 0; i < count; ++i) {
        all.push_back({tick_of(i), level_of(i)});
    }
    if (is_newer(instrument)) {
        // SunVox 2 plays these as if they had blocks of their own.
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (i > 0 && all[i].tick < all[i - 1].tick) {
                all.resize(i);
                break;
            }
            all[i].level *= top_level / 64;
        }
        envelope.end = static_cast<std::uint32_t>(all.back().tick);
        envelope.levels = fine_envelope_levels(all);
        return;
    }
    envelope.levels = envelope_levels(all);
    for (auto& level : envelope.levels) {
        level = static_cast<std::uint16_t>(level * scale);
    }
}

bool Sampler::read_envelope(Envelope& envelope, std::span<const std::byte> block) {
    namespace at = envelope_offset;
    envelope = {};
    if (block.size() < envelope_header) {
        return false;
    }
    const auto flags = read_u16(block, at::flags);
    const auto count = std::min(static_cast<std::size_t>(read_u16(block, at::point_count)),
                                (block.size() - envelope_header) / 4);
    envelope.on = (flags & 1) != 0 && count > 0;
    envelope.sustained = (flags & sustained_flag) != 0;
    envelope.looped = (flags & looped_flag) != 0;
    envelope.gain = read_u8(block, at::gain);
    envelope.velocity_influence = std::min(read_u8(block, at::velocity_influence), 100);
    if (!envelope.on) {
        return true;
    }
    std::vector<EnvelopePoint> points;
    for (std::size_t i = 0; i < count; ++i) {
        points.push_back({read_u16(block, envelope_header + i * 4),
                          std::min(read_u16(block, envelope_header + i * 4 + 2), top_level)});
        if (i > 0 && points[i].tick < points[i - 1].tick) {
            points.pop_back(); // Out of order.
            break;
        }
    }
    const auto tick_at = [&](std::size_t offset) {
        const auto point = static_cast<std::size_t>(read_u16(block, offset));
        return static_cast<std::uint32_t>(points[std::min(point, points.size() - 1)].tick);
    };
    envelope.sustain = tick_at(at::sustain);
    envelope.loop_start = tick_at(at::loop_start);
    envelope.loop_end = tick_at(at::loop_end);
    envelope.end = static_cast<std::uint32_t>(points.back().tick);
    envelope.levels = fine_envelope_levels(points);
    return true;
}

bool Sampler::read_sample(Sample& sample, std::span<const std::byte> header,
                          std::span<const std::byte> sound) {
    namespace at = sample_offset;
    const auto type = read_u8(header, at::type);
    const auto format = type >> 4 & 3; // Integers of 8 or 16 bits, or 32-bit float.
    if (header.size() < at::header_end || format == 3) {
        return false;
    }
    sample.channels = (type & 0x40) != 0 ? 2 : 1;
    const std::size_t value_size = std::size_t{1} << static_cast<unsigned>(format);
    const std::size_t frames = std::min<std::size_t>(read_u32(header, at::length),
                                                     sound.size() / (value_size * sample.channels));
    const std::size_t values = frames * sample.channels;
    if (format == 2) {
        sample.floats.resize(values);
        for (std::size_t i = 0; i < values; ++i) {
            const auto value = std::bit_cast<float>(read_u32(sound, i * 4));
            sample.floats[i] =
                std::isfinite(value) ? std::clamp(value, -max_sample, max_sample) : 0.0F;
        }
    } else {
        sample.integers.resize(values);
        for (std::size_t i = 0; i < values; ++i) {
            sample.integers[i] = static_cast<std::int16_t>(format == 0 ? read_i8(sound, i) * 256
                                                                       : read_u16(sound, i * 2));
        }
    }
    sample.length = static_cast<std::int64_t>(frames);
    sample.forward = (type & 1) != 0;
    sample.ping_pong = (type & 2) != 0;
    sample.leaves_loop = (type & loop_until_release) != 0;
    if (sample.forward || sample.ping_pong) {
        sample.loop_start = read_u32(header, at::loop_start);
        sample.loop_length = read_u32(header, at::loop_length);
    }
    sample.volume = read_u8(header, at::volume);
    sample.finetune = read_i8(header, at::finetune);
    sample.panning = read_u8(header, at::panning);
    sample.relative_note = read_i8(header, at::relative_note);
    return true;
}

void Sampler::load_data(std::span<const DataBlock> blocks, std::vector<std::string>& issues) {
    namespace at = instrument_offset;
    samples_.clear();
    pitch_envelope_ = {};
    effect_.reset();
    effect_envelopes_ = {};
    const auto instrument = find_data(blocks, 0);
    fine_ = is_newer(instrument);
    if (instrument.empty()) {
        return;
    }
    if (instrument.size() < at::header_end) {
        issues.emplace_back("the instrument is damaged");
        return;
    }
    const bool newer_map = is_newer(instrument) && instrument.size() >= at::newer_map_end;
    for (std::size_t i = 0; i < sample_of_note_.size(); ++i) {
        const std::size_t place = newer_map ? at::newer_sample_of_note + i
                                            : at::sample_of_note + std::min(i, old_notes - 1);
        sample_of_note_[i] = static_cast<std::uint8_t>(read_u8(instrument, place));
    }
    read_envelope(volume_envelope_, instrument, false);
    read_envelope(panning_envelope_, instrument, true);
    read_newer_envelopes(blocks, issues);
    read_effect(blocks, issues);
    vibrato_ = {read_u8(instrument, at::vibrato) & 3, read_u8(instrument, at::vibrato + 1),
                read_u8(instrument, at::vibrato + 2), read_u8(instrument, at::vibrato + 3)};
    fadeout_ = read_u16(instrument, at::fadeout);
    instrument_volume_ = std::min(read_u8(instrument, at::volume), 64);
    instrument_finetune_ = read_i8(instrument, at::finetune);
    instrument_relative_note_ = read_i8(instrument, at::relative_note);

    // A note can only choose one of 256.
    samples_.resize(
        static_cast<std::size_t>(std::min(read_u16(instrument, at::sample_count), 256)));
    for (std::size_t i = 0; i < samples_.size(); ++i) {
        const auto number = static_cast<std::uint32_t>(i);
        const auto header = find_data(blocks, 2 * number + 1);
        const auto sound = find_data(blocks, 2 * number + 2);
        if (header.empty() || sound.empty()) {
            continue; // An unused place.
        }
        if (!read_sample(samples_[i], header, sound)) {
            issues.push_back(std::format("sample {} is damaged", i));
        }
    }
}

void Sampler::read_newer_envelopes(std::span<const DataBlock> blocks,
                                   std::vector<std::string>& issues) {
    std::uint32_t number = envelope_blocks;
    for (auto* envelope : {&volume_envelope_, &panning_envelope_, &pitch_envelope_}) {
        const auto block = find_data(blocks, number);
        ++number;
        if (block.empty()) {
            continue;
        }
        Envelope read;
        if (read_envelope(read, block)) {
            *envelope = std::move(read);
            fine_ = true;
        } else {
            issues.emplace_back("an envelope is damaged");
        }
    }
}

void Sampler::read_effect(std::span<const DataBlock> blocks, std::vector<std::string>& issues) {
    const auto file = find_data(blocks, effect_block);
    if (file.empty()) {
        return;
    }
    bool moves = false;
    for (std::size_t i = 0; i < effect_envelopes; ++i) {
        const auto block =
            find_data(blocks, effect_envelope_blocks + static_cast<std::uint32_t>(i));
        auto& target = effect_envelopes_[i];
        if (!block.empty() && !read_envelope(target.envelope, block)) {
            issues.emplace_back("an envelope is damaged");
        }
        target.number = static_cast<std::size_t>(read_u8(block, envelope_offset::controller));
        moves = moves || target.envelope.on;
    }
    // SunVox leaves the effect out if all of its envelopes are off.
    if (!moves || !fine_) {
        return;
    }
    auto read = formats::read_module(file, 0);
    if (!read.value) {
        issues.push_back(std::format("the effect inside can't be read: {}", read.error));
        return;
    }
    effect_ = std::make_unique<const core::Module>(std::move(*read.value));
}

std::unique_ptr<Module> Sampler::make_effect(const PrepareInfo& info,
                                             std::vector<std::string>& issues) const {
    auto module = info.create != nullptr ? info.create(effect_->type)
                                         : create_from_sunvox_type(effect_->type);
    if (!module || module->descriptor().category == Category::synth ||
        module->descriptor().audio_outputs == 0) {
        return module; // It won't play.
    }
    const auto load = [&] {
        std::vector<DataBlock> blocks;
        for (const auto& data : effect_->data) {
            blocks.push_back({data.index, data.bytes});
        }
        module->load_data(blocks, issues);
    };
    const bool from_data = module->descriptor().controllers_from_data;
    if (from_data) {
        load();
    }
    const auto controllers = module->controllers();
    for (std::size_t i = 0; i < controllers.size(); ++i) {
        const auto value = stored_value(*effect_, controllers[i]);
        module->set_controller(i, controllers[i].contains(value) ? value : controllers[i].initial);
    }
    if (!from_data) {
        load();
    }
    module->prepare(info);
    std::ranges::move(module->issues(), std::back_inserter(issues));
    return module;
}

void Sampler::make_effects(const PrepareInfo& info) {
    effects_.clear();
    effect_issues_.clear();
    effect_is_silent_ = false;
    if (!effect_) {
        return;
    }
    if (info.inside_effect) {
        effect_issues_.emplace_back("an effect inside another one is left out");
        return;
    }
    std::size_t bytes = 1;
    for (const auto& data : effect_->data) {
        bytes += data.bytes.size();
    }
    const auto wanted = static_cast<std::size_t>(values_[polyphony]);
    const auto count = std::clamp<std::size_t>(max_effect_data / bytes, 1, wanted);
    auto inner = info;
    inner.max_frames = effect_chunk;
    inner.smoothing_frames = 0; // The envelopes move in steps, as in SunVox.
    inner.inside_effect = true;
    std::vector<std::string> issues;
    for (std::size_t i = 0; i < count; ++i) {
        inner.seed = mix_bits(info.seed + i);
        std::vector<std::string> repeated;
        auto module = make_effect(inner, i == 0 ? issues : repeated);
        if (!module) {
            effect_issues_.push_back(
                std::format("the effect inside, \"{}\", isn't available", effect_->type));
            return;
        }
        const auto& descriptor = module->descriptor();
        if (descriptor.category == Category::synth || descriptor.audio_outputs == 0) {
            effect_is_silent_ = descriptor.audio_outputs != 0;
            return; // Without outputs, the sound stays as it is.
        }
        effects_.push_back(std::move(module));
    }
    for (const auto& issue : issues) {
        effect_issues_.push_back(std::format("the effect inside: {}", issue));
    }
    if (count < wanted) {
        effect_issues_.push_back(
            std::format("the effect inside is large, so there are only {} voices", count));
    }
    const auto controllers = effects_.front()->controllers();
    for (auto& target : effect_envelopes_) {
        const auto found = std::ranges::find_if(controllers, [&](const ControllerInfo& candidate) {
            return candidate.sunvox_number == target.number + 1 && !candidate.needs_prepare;
        });
        target.controller.reset();
        if (found != controllers.end()) {
            target.controller = static_cast<std::uint16_t>(found - controllers.begin());
        }
    }
}

std::int32_t Sampler::voice_count() const noexcept {
    return effects_.empty()
               ? values_[polyphony]
               : std::min(values_[polyphony], static_cast<std::int32_t>(effects_.size()));
}

Module* Sampler::effect_of(const Voice& voice) noexcept {
    const auto place = static_cast<std::size_t>(&voice - voices_.all().data());
    return place < effects_.size() ? effects_[place].get() : nullptr;
}

void Sampler::prepare(const PrepareInfo& info) {
    info_ = info;
    const std::uint64_t fade_frames = std::max<std::uint64_t>(32ULL * info.sample_rate / 44100, 1);
    fade_step_ = std::max(full_level / static_cast<std::int32_t>(fade_frames), 1);
    shortest_tick_ = (std::uint64_t{64} << 8U) * info.sample_rate / 44100;
    voices_.reset();
    tick_position_ = 0;
    tick_due_ = false;
    taking_ = false;
    listening_ = false;
    song_played_.reset();
    make_effects(info);
}

unsigned Sampler::process(const ProcessArgs& args) noexcept {
    bool audible = false;
    sound_output_ = args.sound_output;
    timing_ = args.timing;
    follow_song(args.timing.playing);
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) {
            record_input(segment);
            for (auto* output : segment.outputs) {
                std::fill_n(output, segment.frames, 0.0F);
            }
            const auto voices = voices_.first(voice_count());
            // The setting can change with every segment.
            const std::uint64_t scaled = std::uint64_t{args.timing.tick_length} *
                                         static_cast<std::uint32_t>(values_[tick_length]) / 128;
            if (fine_) {
                for (auto& voice : voices) {
                    if (voice.playing) {
                        play(voice, voice.tick_position, std::max(scaled, shortest_tick_), segment);
                        audible = true;
                    }
                }
                return;
            }
            // In 1.3b, all voices share their ticks, and a new note starts one at once.
            const std::uint64_t length = std::max<std::uint64_t>(scaled >> 8U, 1) << 8U;
            if (tick_due_) {
                tick_position_ = length;
                tick_due_ = false;
            }
            for (auto& voice : voices) {
                if (voice.playing) {
                    auto position = tick_position_;
                    play(voice, position, length, segment);
                    audible = true;
                }
            }
            if (tick_position_ >= length) {
                tick_position_ = 0;
            }
            tick_position_ = (tick_position_ + (std::uint64_t{segment.frames} << 8U)) % length;
        });
    sound_output_ = nullptr;
    return audible ? 2 : 0;
}

void Sampler::follow_song(bool playing) noexcept {
    // A module that comes into a song that plays already hasn't seen its start.
    const bool played = song_played_.value_or(playing);
    song_played_ = playing;
    if (playing && !played && values_[record_on_play] != 0) {
        set_recording(running);
    } else if (!playing && played && values_[record_until_stop] != 0) {
        set_recording(stopped);
    }
}

void Sampler::set_recording(std::int32_t state) noexcept {
    if (sound_output_ == nullptr) {
        return;
    }
    if (state == running && !taking_) {
        taking_ = true;
        heard_ = false;
        skip_ = 0;
        stride_ = values_[record_reduced] != 0 ? 2 : 1;
        mono_ = values_[record_mono] != 0;
        sound_output_->begin({.sample_rate = info_.sample_rate / stride_,
                              .channels = mono_ ? 1U : 2U,
                              .as_16_bits = values_[record_16_bits] != 0});
    } else if (state == stopped && taking_) {
        taking_ = false;
        sound_output_->end();
    }
    listening_ = taking_ && state == running;
}

void Sampler::record_input(const Segment& segment) noexcept {
    if (!listening_ || sound_output_ == nullptr) {
        return;
    }
    const float* const left = segment.inputs[0];
    const float* const right = mono_ ? nullptr : segment.inputs[1];
    std::uint32_t first = 0;
    if (!heard_) {
        const float threshold = static_cast<float>(values_[record_threshold]) / full_threshold;
        const auto loud = [&](std::uint32_t i) {
            return std::fabs(left[i]) >= threshold ||
                   (right != nullptr && std::fabs(right[i]) >= threshold);
        };
        while (first < segment.frames && !loud(first)) {
            ++first;
        }
        heard_ = first < segment.frames;
    }
    first += skip_;
    if (first >= segment.frames) {
        skip_ = heard_ ? first - segment.frames : 0;
        return;
    }
    const std::uint32_t kept = (segment.frames - first + stride_ - 1) / stride_;
    sound_output_->add(left + first, right != nullptr ? right + first : nullptr, kept, stride_);
    skip_ = first + kept * stride_ - segment.frames;
}

void Sampler::play(Voice& voice, std::uint64_t& position, std::uint64_t length,
                   const Segment& segment) noexcept {
    const bool with_effect = !effects_.empty() || effect_is_silent_;
    const bool gliding = (pitch_envelope_.on || with_effect) && values_[volume_interpolation] != 0;
    std::uint32_t done = 0;
    while (voice.playing) {
        // While the pitch glides, a tick has several parts.
        const std::uint64_t part = gliding ? position * glide_steps / length + 1 : glide_steps;
        // Rounded up, or the position could stay at the end of a part for ever.
        const std::uint64_t part_end =
            (length * std::min(part, glide_steps) + glide_steps - 1) / glide_steps;
        const std::uint64_t until_end = position < part_end ? (part_end - position + 255) >> 8U : 0;
        const auto frames =
            static_cast<std::uint32_t>(std::min<std::uint64_t>(until_end, segment.frames - done));
        if (frames > 0) {
            const std::array outputs{segment.outputs[0] + done, segment.outputs[1] + done};
            if (with_effect) {
                render_with_effect(voice, outputs, frames);
            } else {
                render(voice, outputs, frames, false);
            }
        }
        done += frames;
        position += std::uint64_t{frames} << 8U;
        // At once, even at the end of the segment: events come after the tick.
        if (position >= length) {
            position -= length;
            if (position >= length) {
                position = 0; // The ticks have become shorter, or this is the first one.
            }
            if (voice.playing) {
                tick(voice, static_cast<std::int32_t>(length >> 8U));
            }
        } else if (gliding && position >= part_end) {
            const auto steps = static_cast<std::int32_t>(position * glide_steps / length);
            set_pitch(voice, voice.tick_pitch - voice.glide_from -
                                 rounded_down((voice.glide_to - voice.glide_from) * steps));
            for (auto& place : voice.effect) {
                const std::int32_t value = std::min(
                    place.glide_from + rounded_down((place.glide_to - place.glide_from) * steps),
                    automation_max);
                voice.effect_moved = voice.effect_moved || value != place.value;
                place.value = value;
            }
        }
        if (done == segment.frames) {
            break;
        }
    }
}

void Sampler::handle(const Event& event) noexcept {
    switch (event.type) {
    case EventType::note_on:
        note_on(event);
        break;
    case EventType::note_off:
        if (auto* voice = voices_.find(event.note)) {
            release_voice(*voice);
        }
        break;
    case EventType::pitch:
        if (auto* voice = voices_.find(event.note)) {
            voice->pitch = event.value - voice->pitch_offset;
            set_pitch(*voice, voice->pitch);
        }
        break;
    case EventType::velocity:
        if (auto* voice = voices_.find(event.note)) {
            voice->velocity = event.velocity;
        }
        break;
    case EventType::sample_offset:
    case EventType::relative_offset:
        if (auto* voice = voices_.find(event.note)) {
            const std::int64_t length = samples_[voice->sample].length;
            const std::int64_t position = event.type == EventType::sample_offset
                                              ? event.value
                                              : length * event.value / automation_max;
            const std::int64_t frame = std::clamp<std::int64_t>(position, 0, length - 1);
            // The original sets the fraction to the same number. It's less than a frame.
            voice->position = frame * one + frame % one;
        }
        break;
    case EventType::controller:
        set_controller(event.controller, event.value);
        if (event.controller == reverse) {
            for (auto& voice : voices_.all()) {
                set_reverse(voice, values_[reverse] != 0);
            }
        } else if (event.controller == record) {
            set_recording(values_[record]);
        }
        break;
    case EventType::voice_controller:
        if (auto* voice = voices_.find(event.note)) {
            if (event.controller == panning) {
                voice->panning = event.value;
            } else if (event.controller == reverse) {
                set_reverse(*voice, event.value != 0);
            }
        }
        break;
    case EventType::all_notes_off:
        for (auto& voice : voices_.all()) {
            release_voice(voice);
        }
        break;
    case EventType::stop:
        for (auto& voice : voices_.all()) {
            voice.playing = false;
        }
        break;
    }
}

void Sampler::note_on(const Event& event) noexcept {
    const std::int32_t key = std::max(event.key, 0);
    const std::size_t number =
        sample_of_note_[std::min(static_cast<std::size_t>(key), sample_of_note_.size() - 1)];
    if (number >= samples_.size() || samples_[number].length == 0) {
        return;
    }
    const auto& sample = samples_[number];
    const auto count = static_cast<std::size_t>(voice_count());
    auto& voice =
        fine_ && values_[old_voices] == 0 ? voices_.next_released(count) : voices_.next(count);
    const bool taken = fine_ && voice.playing;
    const auto latest = voice.latest;
    voice = {};
    if (taken) {
        voice.before = latest;
        voice.blend = full_level;
    }
    voice.note = event.note;
    voice.playing = true;
    voice.held = true;
    voice.fresh = true;
    voice.sample = number;
    voice.velocity = event.velocity;
    voice.panning = pan_center;
    voice.fade = values_[attack] != 0 && volume_envelope_.on ? 0 : full_fade;
    if (values_[reverse] != 0) {
        voice.reverse = true;
        voice.backwards = true;
        const std::int64_t end =
            sample.loop_length > 0 ? std::min(sample.loop_start + sample.loop_length, sample.length)
                                   : sample.length;
        voice.position = (end - 1) * one;
        voice.inside_loop = sample.loop_length > 0;
    }

    const std::int32_t tuning = pitch_base - event.key * 256 - event.value;
    const std::int32_t note = std::max(key + sample.relative_note + instrument_relative_note_, 0);
    voice.pitch = (pitch_base / 4 - note * 64 - (sample.finetune >> 1) -
                   (instrument_finetune_ >> 1) - (tuning >> 2)) *
                  4;
    voice.pitch_offset = event.value - voice.pitch;
    set_pitch(voice, voice.pitch);
    voice.tick_position = first_tick; // At once.
    tick_due_ = true;
}

void Sampler::release_voice(Voice& voice) const noexcept {
    voice.held = false;
    if (fine_ && !volume_envelope_.on && voice.playing && voice.ending == 0) {
        voice.ending = full_level;
    }
}

void Sampler::set_reverse(Voice& voice, bool reverse) noexcept {
    if (voice.reverse != reverse) {
        voice.reverse = reverse;
        voice.backwards = !voice.backwards;
    }
}

void Sampler::set_pitch(Voice& voice, std::int64_t pitch) const noexcept {
    constexpr std::int64_t limit = 1 << 20; // Beyond what phase_step() distinguishes.
    const auto clamped = static_cast<std::int32_t>(std::clamp(pitch, -limit, limit));
    voice.step = values_[exact_pitch] != 0
                     ? (std::int64_t{steps_per_second(clamped / 4)} << 16U) / info_.sample_rate
                     : static_cast<std::int64_t>(phase_step(clamped, info_.sample_rate));
}

std::int32_t Sampler::volume_envelope(Voice& voice) const noexcept {
    const auto& envelope = volume_envelope_;
    if (!envelope.on) {
        voice.playing = voice.held || voice.ending != 0;
        return voice.playing ? top_level >> (fine_ ? 0 : old_level_shift) : 0;
    }
    if (envelope.looped && voice.volume_tick >= envelope.loop_end) {
        voice.volume_tick = envelope.loop_start;
    }
    const bool finished = voice.volume_tick >= envelope.end;
    if (finished) {
        voice.volume_tick = envelope.end;
    }
    if (!voice.held) {
        voice.fade = static_cast<std::int32_t>(std::int64_t{voice.fade} * values_[release] >> 15) -
                     fadeout_ * 2;
        if (voice.fade < 0) {
            voice.fade = 0;
            voice.playing = false;
        }
    } else if (voice.fade < full_fade) {
        voice.fade += static_cast<std::int32_t>(std::max<std::int64_t>(
            std::int64_t{full_fade - voice.fade} * (infinite_time - values_[attack]) >> 15, 1));
    }
    std::int32_t level = envelope.at(voice.volume_tick) >> (fine_ ? 0 : old_level_shift);
    level = static_cast<std::int32_t>(std::int64_t{voice.fade} * level >> 16);
    level = level * envelope.gain / 100;
    if (finished && !envelope.looped && level == 0) {
        voice.playing = false;
    }
    if (!envelope.sustained || !voice.held || voice.volume_tick < envelope.sustain) {
        ++voice.volume_tick;
    }
    return level;
}

std::int32_t Sampler::panning_envelope(Voice& voice) const noexcept {
    const auto& envelope = panning_envelope_;
    if (!envelope.on) {
        return fine_ ? middle_level : pan_center;
    }
    if (envelope.looped && voice.panning_tick >= envelope.loop_end) {
        voice.panning_tick = envelope.loop_start;
    }
    if (fine_) {
        const std::int32_t level = follow(envelope, voice, voice.panning_tick);
        return level + middle_level;
    }
    // At its end, the envelope alternates between the last two positions.
    if (voice.panning_tick >= envelope.end && voice.panning_tick > 0) {
        --voice.panning_tick;
    }
    const std::int32_t result = envelope.at(voice.panning_tick) >> (old_level_shift + 2);
    if (!envelope.sustained || !voice.held || voice.panning_tick < envelope.sustain) {
        ++voice.panning_tick;
    }
    return result;
}

std::int32_t Sampler::scaled(std::int32_t level, std::int32_t gain, std::int32_t influence,
                             const Voice& voice) noexcept {
    const std::int32_t loud = level * gain / 100;
    const std::int32_t played = loud * voice.velocity >> 8; // Rounded down, as in SunVox.
    return (loud * (100 - influence) + played * influence) / 100;
}

std::int32_t Sampler::follow(const Envelope& envelope, const Voice& voice,
                             std::uint32_t& tick) noexcept {
    if (envelope.looped && tick >= envelope.loop_end) {
        tick = envelope.loop_start;
    }
    tick = std::min(tick, envelope.end);
    const std::int32_t result =
        scaled(envelope.at(tick) - middle_level, envelope.gain, envelope.velocity_influence, voice);
    if (!envelope.sustained || !voice.held || tick < envelope.sustain) {
        ++tick;
    }
    return result;
}

std::int32_t Sampler::follow_effect(const Envelope& envelope, const Voice& voice,
                                    std::uint32_t& tick) noexcept {
    if (envelope.looped && tick >= envelope.loop_end) {
        tick = envelope.loop_start;
    }
    tick = std::min(tick, envelope.end);
    const std::int32_t level =
        scaled(envelope.at(tick), envelope.gain, envelope.velocity_influence, voice);
    if (!envelope.sustained || !voice.held || tick < envelope.sustain) {
        ++tick;
    }
    return level & 0xFFFF; // More than 16 bits turn over in SunVox.
}

std::int32_t Sampler::vibrato(Voice& voice) const noexcept {
    std::int32_t change = 0;
    switch (vibrato_.type) {
    case 0: // Sine.
        change =
            half_sine[static_cast<std::size_t>(voice.vibrato_phase & 255)] * vibrato_.depth >> 8;
        if (voice.vibrato_phase > 0) {
            change = -change;
        }
        break;
    case 1: // Ramp.
        change = (-voice.vibrato_phase >> 1) * vibrato_.depth >> 4;
        break;
    case 2: // Square.
        change = vibrato_.depth * 127 >> 4;
        if (voice.vibrato_phase < 0) {
            change = -change;
        }
        break;
    default: // Random, which does nothing in the original either.
        break;
    }
    if (vibrato_.sweep != 0) {
        change = change * voice.vibrato_sweep / vibrato_.sweep;
        voice.vibrato_sweep = std::min(voice.vibrato_sweep + 2, vibrato_.sweep);
    }
    voice.vibrato_phase += vibrato_.rate * 2;
    if (voice.vibrato_phase > 255) {
        voice.vibrato_phase -= 512;
    }
    return change * 4;
}

void Sampler::tick(Voice& voice, std::int32_t tick_frames) noexcept {
    const auto& sample = samples_[voice.sample];
    const bool first = voice.fresh;
    const std::int32_t level = volume_envelope(voice);
    if (fine_ && !voice.playing && values_[volume_interpolation] != 0 && !voice.fresh) {
        voice.playing = voice.gain_target != decltype(voice.gain_target){}; // Until it is silent.
    }
    // From the left to the right; the sides then go up to 512, or 32768 if the levels are finer.
    const std::int32_t width = fine_ ? top_level : 2 * pan_center;
    const std::int32_t offset = values_[panning] + voice.panning + sample.panning - 3 * pan_center;
    const std::int32_t pan =
        std::clamp(panning_envelope(voice) + offset * (width / (2 * pan_center)), 0, width);
    const std::int32_t loudest = fine_ ? top_level : 512;
    const std::int32_t slope = 2 * loudest / width;
    const std::array<std::int32_t, max_channels> sides{std::min((width - pan) * slope, loudest),
                                                       std::min(pan * slope, loudest)};
    std::int32_t velocity = values_[ignore_velocity] != 0 ? max_velocity : voice.velocity;
    if (const std::int32_t influence = volume_envelope_.velocity_influence; influence != 0) {
        velocity = velocity * (100 * max_velocity - influence * (max_velocity - voice.velocity)) /
                   (100 * max_velocity);
    }
    std::array<std::int32_t, max_channels> target{};
    for (std::size_t c = 0; c < max_channels; ++c) {
        // Every step rounds, as in the original.
        target[c] = level * instrument_volume_ >> 6;
        target[c] =
            static_cast<std::int32_t>(std::int64_t{target[c]} * sides[c] >> (fine_ ? 16 : 10));
        target[c] = target[c] * sample.volume / 64;
        target[c] = target[c] * values_[volume] / 256;
        target[c] = target[c] * velocity / 256;
    }
    if (values_[volume_interpolation] != 0) {
        if (voice.fresh) {
            voice.gain_target =
                values_[attack] != 0 && volume_envelope_.on ? decltype(target){} : target;
            voice.fresh = false;
        }
        voice.ramp = static_cast<std::uint32_t>(tick_frames);
        for (std::size_t c = 0; c < max_channels; ++c) {
            voice.gain_step[c] = (target[c] - voice.gain_target[c]) * 4096 / tick_frames;
            voice.gain[c] = voice.gain_target[c] * 4096;
        }
        voice.gain_target = target;
    } else {
        for (std::size_t c = 0; c < max_channels; ++c) {
            voice.gain[c] = target[c] * 4096;
        }
        voice.fresh = voice.fresh && !fine_; // The next ramp begins at 0, as in SunVox 2.
    }
    std::int64_t pitch = voice.pitch;
    if (vibrato_.depth != 0) {
        pitch += vibrato(voice);
    }
    voice.tick_pitch = pitch;
    if (pitch_envelope_.on) {
        std::int32_t change = follow(pitch_envelope_, voice, voice.pitch_tick);
        if (values_[volume_interpolation] != 0) {
            // SunVox glides between levels of 16 bits, so a high gain can turn them over.
            change = ((change + middle_level) & 0xFFFF) - middle_level;
        }
        voice.glide_from = first ? change : voice.glide_to;
        voice.glide_to = change;
        pitch -= values_[volume_interpolation] != 0 ? voice.glide_from : change;
    }
    set_pitch(voice, pitch);
    if (!effects_.empty()) {
        tick_effect(voice, first);
    }
}

void Sampler::tick_effect(Voice& voice, bool first) noexcept {
    auto* const effect = effect_of(voice);
    if (effect == nullptr) {
        return;
    }
    const auto controllers = effect->controllers();
    for (std::size_t i = 0; i < effect_envelopes; ++i) {
        const auto& [envelope, number, controller] = effect_envelopes_[i];
        auto& place = voice.effect[i];
        if (!envelope.on || !controller) {
            continue;
        }
        const std::int32_t next = follow_effect(envelope, voice, place.tick);
        place.glide_from = first ? next : place.glide_to;
        place.glide_to = next;
        const std::int32_t value =
            std::min(values_[volume_interpolation] != 0 ? place.glide_from : next, automation_max);
        voice.effect_moved = voice.effect_moved || first || value != place.value;
        place.value = value;
        if (first) {
            const auto info = controllers[*controller].in_unit(
                [&](std::size_t index) { return effect->controller(index); });
            effect->set_controller(*controller, in_range(info, value));
        }
    }
    if (first) {
        voice.effect_stops = !effect->begin_again();
    }
}

std::int32_t Sampler::advance_level(Voice& voice) const noexcept {
    if (values_[volume_interpolation] != 0 && voice.ramp > 0) {
        for (std::size_t c = 0; c < max_channels; ++c) {
            voice.gain[c] += voice.gain_step[c];
        }
        --voice.ramp;
    }
    if (voice.ending == 0) {
        return full_level;
    }
    const std::int32_t fade = voice.ending;
    voice.ending = std::max(voice.ending - fade_step_, 0);
    if (voice.ending == 0) {
        voice.playing = false;
    }
    return fade;
}

void Sampler::put(Voice& voice, std::size_t channel, float value, std::int32_t fade,
                  float& output) noexcept {
    if (fade != full_level) {
        value = value * from_int16(fade);
    }
    if (voice.blend > 0) {
        value += (voice.before[channel] - value) * from_int16(voice.blend);
    }
    voice.latest[channel] = value;
    output += value;
}

void Sampler::render_with_effect(Voice& voice, std::array<float*, max_channels> outputs,
                                 std::uint32_t frames) noexcept {
    std::uint32_t done = 0;
    while (done < frames && voice.playing) {
        const std::uint32_t wanted = std::min(frames - done, effect_chunk);
        const std::uint32_t made =
            render(voice, {effect_input_[0].data(), effect_input_[1].data()}, wanted, true);
        const bool ends = !voice.playing;
        voice.playing = true;
        unsigned channels = 0;
        if (auto* const effect = effect_of(voice); effect != nullptr) {
            std::array<Event, effect_envelopes + 1> events;
            std::size_t count = 0;
            if (voice.effect_stops) {
                events[count++] = {.type = EventType::stop};
                voice.effect_stops = false;
            }
            // All of them, because the last one counts if several move the same controller.
            for (std::size_t i = 0; voice.effect_moved && i < effect_envelopes; ++i) {
                const auto& target = effect_envelopes_[i];
                if (target.envelope.on && target.controller) {
                    const auto& info = effect->controllers()[*target.controller];
                    const std::int32_t level = voice.effect[i].value;
                    const std::int32_t value = in_range(info, level);
                    events[count++] = {.type = EventType::controller,
                                       .controller = *target.controller,
                                       .value = value,
                                       .automation =
                                           info.scaling == Scaling::level ? level : value};
                }
            }
            voice.effect_moved = false;
            channels =
                effect->process({.frames = made,
                                 .timing = timing_,
                                 .inputs = {effect_input_[0].data(), effect_input_[1].data()},
                                 .outputs = {effect_output_[0].data(), effect_output_[1].data()},
                                 .events = std::span(events).first(count)});
        }
        for (std::uint32_t i = 0; i < made && voice.playing; ++i) {
            const std::int32_t fade = advance_level(voice);
            for (std::size_t c = 0; c < max_channels; ++c) {
                const float value = channels == 0 ? 0.0F : effect_output_[channels == 1 ? 0 : c][i];
                put(voice, c, value * from_int16(voice.gain[c] >> 12), fade, outputs[c][done + i]);
            }
            voice.blend = std::max(voice.blend - fade_step_, 0);
        }
        voice.playing = voice.playing && !ends;
        done += made;
    }
}

template <typename ValueAt>
std::uint32_t Sampler::render(Voice& voice, const Sample& sample,
                              std::array<float*, max_channels> outputs, std::uint32_t frames,
                              bool plain, ValueAt value_at) noexcept {
    const std::int64_t loop_end = sample.loop_start + sample.loop_length;
    const bool left = sample.leaves_loop && !voice.held && sample.loop_length > 0;
    const bool looped = sample.loop_length > 0 && !left;
    if (left) {
        voice.backwards = false;
    }
    const std::int32_t gain_shift = fine_ ? 12 : 7;
    // Mirrors the position into the loop if it has left it in an odd number of steps.
    const auto fold = [&](std::int64_t passes) {
        voice.backwards = (passes & 1) != 0;
        if (voice.backwards) {
            voice.position =
                (2 * sample.loop_start + sample.loop_length * (passes + 1)) * one - voice.position;
        } else {
            voice.position -= sample.loop_length * passes * one;
        }
    };
    // The frames before and after, for the interpolation.
    const auto places_around = [&](std::int64_t frame) {
        const auto after = [&](std::int64_t place) {
            if (looped && place >= loop_end - 1) {
                return sample.ping_pong ? place : sample.loop_start;
            }
            return std::min(place + 1, sample.length - 1);
        };
        std::array places{std::max<std::int64_t>(frame - 1, 0), frame, after(frame),
                          std::int64_t{0}};
        places[3] = after(places[2]);
        if (looped && sample.ping_pong && frame >= loop_end - 1) {
            places[3] = std::max(frame - 1, sample.loop_start); // On the way back.
        }
        if (looped && voice.inside_loop && frame == sample.loop_start) {
            places[0] = sample.ping_pong ? frame : std::min(loop_end, sample.length) - 1;
        }
        return places;
    };
    for (std::uint32_t i = 0; i < frames; ++i) {
        if (looped && whole(voice.position) >= loop_end) {
            voice.inside_loop = true;
            const std::int64_t beyond = whole(voice.position) - sample.loop_start;
            if (sample.forward) {
                voice.position -= beyond / sample.loop_length * sample.loop_length * one;
            } else {
                fold(beyond / sample.loop_length);
            }
        }
        if (looped && voice.backwards && whole(voice.position) < sample.loop_start) {
            voice.inside_loop = true;
            const std::int64_t before = sample.loop_start * one - voice.position;
            voice.position = before + sample.loop_start * one;
            fold(whole(before) / sample.loop_length);
        }
        std::int64_t frame = whole(voice.position);
        if (frame >= sample.length) {
            if (!voice.backwards) {
                voice.playing = false;
                return i;
            }
            frame = sample.length - 1; // Turning exactly at the end of the sound.
        }
        if (frame < 0) {
            voice.playing = false; // Backwards, through the beginning.
            return i;
        }
        const auto places = places_around(frame);
        const auto part = static_cast<std::int32_t>(voice.position & (one - 1)) >> 1;
        voice.position += voice.backwards ? -voice.step : voice.step;
        const auto value_of = [&](std::size_t c, std::int32_t gain) {
            return value_at(
                [&](std::size_t place) {
                    return static_cast<std::size_t>(places[place]) * sample.channels +
                           c % sample.channels;
                },
                part, gain);
        };
        if (plain) {
            for (std::size_t c = 0; c < max_channels; ++c) {
                outputs[c][i] = value_of(c, full_level);
            }
            continue;
        }
        const std::int32_t fade = advance_level(voice);
        for (std::size_t c = 0; c < max_channels; ++c) {
            put(voice, c, value_of(c, voice.gain[c] >> gain_shift), fade, outputs[c][i]);
        }
        voice.blend = std::max(voice.blend - fade_step_, 0);
        if (!voice.playing) {
            return i + 1;
        }
    }
    return frames;
}

std::uint32_t Sampler::render(Voice& voice, std::array<float*, max_channels> outputs,
                              std::uint32_t frames, bool plain) noexcept {
    const auto& sample = samples_[voice.sample];
    const std::int32_t kind = values_[interpolation];
    const auto& integers = sample.integers;
    const auto& floats = sample.floats;
    // Each gets the index of a value from its place: before, here, next, after that.
    if (floats.empty()) {
        return render(
            voice, sample, outputs, frames, plain,
            [&](auto index, std::int32_t part, std::int32_t gain) {
                std::int32_t value = integers[index(1)];
                if (kind == linear) {
                    value = (value * (32767 - part) + integers[index(2)] * part) >> 15;
                } else if (kind == cubic) {
                    value = static_cast<std::int32_t>(
                        spline({static_cast<float>(integers[index(0)]), static_cast<float>(value),
                                static_cast<float>(integers[index(2)]),
                                static_cast<float>(integers[index(3)])},
                               from_int16(part)));
                }
                return from_int16(static_cast<std::int32_t>(std::int64_t{value} * gain >> 15));
            });
    } else {
        return render(
            voice, sample, outputs, frames, plain,
            [&](auto index, std::int32_t part, std::int32_t gain) {
                float value = floats[index(1)];
                if (kind == linear) {
                    value = value * from_int16(32767 - part) + floats[index(2)] * from_int16(part);
                } else if (kind == cubic) {
                    value = spline({floats[index(0)], value, floats[index(2)], floats[index(3)]},
                                   from_int16(part));
                }
                return value * from_int16(gain);
            });
    }
}

} // namespace tracker::modules
