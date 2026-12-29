#pragma once

#include "core/project.h"
#include "tests/sunvox_builder.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <string_view>
#include <utility>
#include <vector>

/// Data blocks for the Sampler and SpectraVoice, as SunVox 1.3b stores them.
namespace tracker::tests {

struct EnvelopeData {
    int flags = 0;                           ///< 1 is on, 2 sustain and 4 loop.
    std::vector<std::pair<int, int>> points; ///< Tick and level, up to 64.
    int sustain = 0;                         ///< Numbers of points.
    int loop_start = 0;
    int loop_end = 0;
};

/// An envelope in a block of its own, as SunVox 2 stores it.
struct FineEnvelopeData {
    int flags = 0;
    int controller = 0; ///< Of the effect inside, counted from 0. For its envelopes.
    int gain = 100;     ///< In percent, like the next one.
    int velocity_influence = 0;
    std::vector<std::pair<int, int>> points; ///< Tick and level, up to 32768.
    int sustain = 0;
    int loop_start = 0;
    int loop_end = 0;
};

/// A decaying tone with some noise, louder on the left.
struct SampleData {
    int format = 1; ///< 8 bits, 16 bits or float.
    bool stereo = false;
    std::uint32_t frames = 1000;
    int loop = 0; ///< None, forward or ping-pong.
    std::uint32_t loop_start = 0;
    std::uint32_t loop_length = 0;
    int volume = 64;
    int finetune = 0;
    int panning = 128;
    int relative_note = 0;
};

struct InstrumentData {
    std::vector<SampleData> samples;
    std::array<int, 96> sample_of_note{};
    EnvelopeData volume;
    EnvelopeData panning;
    int vibrato_type = 0;
    int vibrato_sweep = 0;
    int vibrato_depth = 0;
    int vibrato_rate = 0;
    int fadeout = 0;
    int level = 64;
    int finetune = 0;
    int relative_note = 0;
    bool stored_levels = true; ///< Newer files have only the points.
    /// For volume, panning and pitch. With any, this is an instrument of SunVox 2.
    std::vector<FineEnvelopeData> fine;
};

struct Harmonic {
    int frequency = 0;
    int volume = 0;
    int width = 0;
    int type = 0;
};

/// Writes a little-endian number over existing bytes.
inline void put(std::vector<std::byte>& bytes, std::size_t offset, std::uint32_t value,
                std::size_t size) {
    for (std::size_t i = 0; i < size; ++i) {
        bytes.at(offset + i) = static_cast<std::byte>(value >> (8 * i) & 0xFFU);
    }
}
inline void put(std::vector<std::byte>& bytes, std::size_t offset, int value, std::size_t size) {
    put(bytes, offset, static_cast<std::uint32_t>(value), size);
}

inline std::vector<std::byte> sound_bytes(const SampleData& sample) {
    std::mt19937 generator(sample.frames);
    const std::size_t channels = sample.stereo ? 2 : 1;
    const std::size_t size = std::size_t{1} << static_cast<unsigned>(sample.format);
    std::vector<std::byte> bytes(sample.frames * channels * size);
    for (std::size_t i = 0; i < sample.frames * channels; ++i) {
        const auto time = static_cast<double>(i / channels);
        const double noise = static_cast<double>(generator() % 2001) / 1000.0 - 1.0;
        const double value = (std::sin(time * 0.05) * 0.8 + noise * 0.1) *
                             (1.0 - 0.5 * time / sample.frames) * (i % channels == 0 ? 1.0 : 0.5);
        const auto bits = sample.format == 2
                              ? std::bit_cast<std::uint32_t>(static_cast<float>(value))
                              : static_cast<std::uint32_t>(static_cast<std::int32_t>(
                                    value * (sample.format == 0 ? 127.0 : 32767.0)));
        put(bytes, i * size, bits, size);
    }
    return bytes;
}

inline void put_envelope(std::vector<std::byte>& bytes, const EnvelopeData& envelope,
                         std::size_t part, bool levels) {
    const auto count = envelope.points.size();
    for (std::size_t i = 0; i < count; ++i) {
        put(bytes, 132 + part * 48 + i * 4, envelope.points[i].first, 2);
        put(bytes, 134 + part * 48 + i * 4, envelope.points[i].second, 2);
    }
    put(bytes, 228 + part, static_cast<std::uint32_t>(count), 1);
    put(bytes, 230 + part * 3, envelope.sustain, 1);
    put(bytes, 231 + part * 3, envelope.loop_start, 1);
    put(bytes, 232 + part * 3, envelope.loop_end, 1);
    put(bytes, 236 + part, envelope.flags, 1);
    for (std::size_t i = 0; levels && i + 1 < count; ++i) {
        const auto [from, start] = envelope.points[i];
        const auto [to, end] = envelope.points[i + 1];
        for (int tick = from; tick <= to; ++tick) {
            put(bytes, 250 + part * 1024 + static_cast<std::size_t>(tick) * 2,
                start * 16 + (end - start) * 16 * (tick - from) / std::max(to - from, 1), 2);
        }
    }
}

inline std::vector<std::byte> envelope_bytes(const FineEnvelopeData& envelope) {
    std::vector<std::byte> bytes(20 + envelope.points.size() * 4);
    put(bytes, 0, envelope.flags, 2);
    put(bytes, 2, envelope.controller, 1);
    put(bytes, 3, envelope.gain, 1);
    put(bytes, 4, envelope.velocity_influence, 1);
    put(bytes, 8, static_cast<std::uint32_t>(envelope.points.size()), 2);
    put(bytes, 10, envelope.sustain, 2);
    put(bytes, 12, envelope.loop_start, 2);
    put(bytes, 14, envelope.loop_end, 2);
    for (std::size_t i = 0; i < envelope.points.size(); ++i) {
        put(bytes, 20 + i * 4, envelope.points[i].first, 2);
        put(bytes, 22 + i * 4, envelope.points[i].second, 2);
    }
    return bytes;
}

/// A module in a file of its own, as a Sampler keeps its effect.
inline std::vector<std::byte> effect_file(std::string_view type,
                                          const std::vector<std::int32_t>& controllers) {
    SunvoxBuilder file;
    file.chunk("SSYN").values("VERS", {0x02010400}).values("SFFF", {0x51});
    file.text("SNAM", type).text("STYP", type);
    for (const auto value : controllers) {
        file.values("CVAL", {value});
    }
    return file.chunk("SEND").file();
}

/// Puts an effect into the data of a Sampler, with up to four envelopes for it.
inline void add_effect(std::vector<core::ModuleData>& data, std::vector<std::byte> file,
                       const std::vector<FineEnvelopeData>& envelopes) {
    std::uint32_t number = 0x105;
    for (const auto& envelope : envelopes) {
        data.push_back({number, envelope_bytes(envelope), {}, {}});
        ++number;
    }
    data.push_back({0x10A, std::move(file), {}, {}});
}

inline std::vector<core::ModuleData> instrument_data(const InstrumentData& instrument) {
    std::vector<core::ModuleData> result(1);
    auto& bytes = result[0].bytes;
    bytes.resize(instrument.stored_levels ? 2364 : 400);
    put(bytes, 28, static_cast<std::uint32_t>(instrument.samples.size()), 2);
    for (std::size_t i = 0; i < instrument.sample_of_note.size(); ++i) {
        put(bytes, 36 + i, instrument.sample_of_note[i], 1);
    }
    put_envelope(bytes, instrument.volume, 0, instrument.stored_levels);
    put_envelope(bytes, instrument.panning, 1, instrument.stored_levels);
    put(bytes, 238, instrument.vibrato_type, 1);
    put(bytes, 239, instrument.vibrato_sweep, 1);
    put(bytes, 240, instrument.vibrato_depth, 1);
    put(bytes, 241, instrument.vibrato_rate, 1);
    put(bytes, 242, instrument.fadeout, 2);
    put(bytes, 244, instrument.level, 1);
    put(bytes, 245, instrument.finetune, 1);
    put(bytes, 246, 128, 1);
    put(bytes, 247, instrument.relative_note, 1);
    if (!instrument.fine.empty()) {
        bytes.resize(std::max<std::size_t>(bytes.size(), 400));
        put(bytes, 252, 0x53414D50U, 4); // "PMAS".
        put(bytes, 256, 6, 4);
        for (std::size_t i = 0; i < 128; ++i) {
            put(bytes, 260 + i, instrument.sample_of_note[std::min<std::size_t>(i, 95)], 1);
        }
    }
    for (const auto& sample : instrument.samples) {
        const auto index = static_cast<std::uint32_t>(result.size());
        std::vector<std::byte> header(44);
        put(header, 0, sample.frames, 4);
        put(header, 4, sample.loop_start, 4);
        put(header, 8, sample.loop_length, 4);
        put(header, 12, sample.volume, 1);
        put(header, 13, sample.finetune, 1);
        put(header, 14, sample.loop | sample.format << 4 | (sample.stereo ? 0x40 : 0), 1);
        put(header, 15, sample.panning, 1);
        put(header, 16, sample.relative_note, 1);
        result.push_back({index, std::move(header), {}, {}});
        result.push_back({index + 1,
                          sound_bytes(sample),
                          (1U << static_cast<unsigned>(sample.format)) | (sample.stereo ? 8U : 0U),
                          {}});
    }
    for (std::size_t i = 0; i < instrument.fine.size(); ++i) {
        result.push_back(
            {0x102 + static_cast<std::uint32_t>(i), envelope_bytes(instrument.fine[i]), {}, {}});
    }
    return result;
}

inline std::vector<core::ModuleData> harmonic_data(const std::vector<Harmonic>& harmonics) {
    std::vector<core::ModuleData> result(4);
    for (std::uint32_t i = 0; i < result.size(); ++i) {
        result[i].index = i;
        result[i].bytes.resize(i == 0 ? 32 : 16);
    }
    for (std::size_t i = 0; i < harmonics.size(); ++i) {
        put(result[0].bytes, i * 2, harmonics[i].frequency, 2);
        put(result[1].bytes, i, harmonics[i].volume, 1);
        put(result[2].bytes, i, harmonics[i].width, 1);
        put(result[3].bytes, i, harmonics[i].type, 1);
    }
    return result;
}

} // namespace tracker::tests
