// Ported from the SunVox 1.3b engine, psynth/psynths_spectravoice.cpp.
// Copyright (C) 2002 - 2008 Alex Zolotov <nightradio@gmail.com>
// BSD-3-Clause; see THIRD_PARTY_NOTICES.md for the notice and PROVENANCE.md for the changes.

#include "modules/spectravoice.h"

#include "modules/frequency.h"
#include "modules/sine_table.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <format>
#include <utility>

namespace tracker::modules {

namespace {

constexpr std::uint32_t smallest_wave = 4096;
constexpr std::uint32_t start_distance = 333; ///< Between the beginnings of successive notes.

/// The generator from the C standard's example of rand().
class Random {
public:
    explicit Random(std::uint32_t seed) noexcept : state_(seed) {}

    std::uint32_t next() noexcept {
        state_ = state_ * 1103515245U + 12345U;
        return state_ >> 16U & 0x7FFFU;
    }

private:
    std::uint32_t state_;
};

/// The loudness of a harmonic around its frequency, from half its width below to half above.
using Distribution = std::array<std::int32_t, 256>;

Distribution make_distribution(std::int32_t shape, std::int32_t width) {
    Distribution result{};
    if (shape == SpectraVoice::square_shape) {
        result.fill(255);
    } else if (shape == SpectraVoice::sine_shape) {
        for (std::size_t i = 0; i < 128; ++i) {
            const std::int32_t half = half_sine[i * 2] / 2;
            result[i + 64] = 127 + half;
            result[(i + 192) % 256] = 127 - half;
        }
    } else if (shape == SpectraVoice::random_shape) {
        Random random(static_cast<std::uint32_t>(width));
        for (int i = 0; i < 8; ++i) {
            result[random.next() & 255U] = 255;
        }
        result[127] = 255;
        result[126] = result[128] = 128;
    } else if (shape >= SpectraVoice::triangle1 && shape <= SpectraVoice::wide_overtones4) {
        for (std::size_t i = 0; i < 128; ++i) {
            auto level = static_cast<std::int32_t>(i) * 2;
            if (shape != SpectraVoice::triangle1) {
                level = level * level / 256;
                level = level * level / 256;
            }
            result[i] = result[255 - i] = level;
        }
    } else {
        std::copy(half_sine.begin(), half_sine.end(), result.begin());
    }
    return result;
}

/// Metal keeps only some lines of a half sine as wide as the whole spectrum, at random places. The
/// level of each is the square of a random number.
class MetalLines {
public:
    MetalLines(std::int32_t seed, std::uint32_t size) noexcept
        : random_(static_cast<std::uint32_t>(seed)),
          // Out of 256 places, 11 have a line in the smallest wave, and 2 fewer with each doubling.
          first_line_(std::min(
              243U + 2U * static_cast<std::uint32_t>(std::bit_width(size / smallest_wave)), 255U)) {
    }

    /// To be called for every place in turn.
    [[nodiscard]] std::int32_t next(std::int32_t level) noexcept {
        if ((random_.next() & 255U) < first_line_) {
            return 0;
        }
        const auto root = static_cast<std::int32_t>(random_.next() & 255U);
        return level * (root * root / 255) / 255;
    }

private:
    Random random_;
    std::uint32_t first_line_;
};

/// After a metal harmonic, the lowest places fade out, with everything that is there already.
template <typename Scale> void fade_low_places(std::uint32_t size, Scale scale) {
    const std::uint32_t end = size / 64;
    for (std::uint32_t bin = 0; bin < end; ++bin) {
        const float part = static_cast<float>(bin) / static_cast<float>(end);
        scale(static_cast<std::size_t>(bin), part * part);
    }
}

/// How a harmonic is repeated at multiples of its frequency.
struct Repetition {
    std::int32_t count = 1;
    std::int32_t volume_percent = 100; ///< Of the one before.
    std::int32_t wider = 0;            ///< Added to the width each time.
};

constexpr Repetition repetition_of(std::int32_t shape) noexcept {
    constexpr std::array<std::int32_t, 4> percents{80, 60, 50, 25};
    if (shape >= SpectraVoice::organ1 && shape <= SpectraVoice::organ4) {
        return {8, 100, shape == SpectraVoice::organ1 ? 0 : 1 << (shape - SpectraVoice::organ1)};
    }
    if (shape >= SpectraVoice::overtones1 && shape <= SpectraVoice::wide_overtones4) {
        const auto number = static_cast<std::size_t>(shape - SpectraVoice::overtones1);
        return {16, percents[number % 4], number < 4 ? 0 : static_cast<std::int32_t>(number) + 4};
    }
    return {};
}

/// Calls `add` with the place and the level of everything that a harmonic adds to the spectrum of a
/// wave with `size` steps. Repeated harmonics can reach a place several times.
template <typename Add>
void spread(const SpectraVoice::Harmonic& item, std::size_t number, std::uint32_t size, Add add) {
    const auto length = static_cast<std::int32_t>(size);
    const auto distribution = make_distribution(item.shape, item.width);
    const auto repetition = repetition_of(item.shape);
    const bool metal = item.shape == SpectraVoice::metal_shape;
    MetalLines lines(item.width + static_cast<std::int32_t>(number), size);
    std::int32_t width = item.width;
    std::int32_t volume = item.volume;
    for (std::int32_t multiple = 1; multiple <= repetition.count; ++multiple) {
        if (multiple > 1) {
            width += repetition.wider;
            volume = volume * repetition.volume_percent / 100;
            if (volume == 0) {
                break;
            }
        }
        const std::int32_t base =
            std::min(static_cast<std::int32_t>(std::int64_t{item.frequency} * length /
                                               SpectraVoice::top_frequency),
                     length - 1);
        const std::int32_t center = base * multiple / 2;
        const std::int32_t reach =
            metal ? length / 2 : std::max((width + 1) * (length / 16) / 256 / 2, 1);
        const std::int32_t last = std::min(center + reach, length / 2 - 1);
        for (std::int32_t bin = std::max(center - reach, 0); bin <= last; ++bin) {
            const std::int32_t place = (bin - center) * ((128 << 14) / reach) >> 14;
            if (place < -128 || place >= 128) {
                continue;
            }
            std::int32_t level = distribution[static_cast<std::size_t>(128 + place)];
            if (metal) {
                level = lines.next(level);
            }
            add(static_cast<std::size_t>(bin), volume * level / 256);
        }
    }
}

/// In-place Fourier transform. The size is a power of two, up to 131072.
void transform(std::vector<float>& real, std::vector<float>& imaginary) {
    // The sine of pi, pi / 2, pi / 4 and so on, negated. Kept as in the original, whose rounding
    // decides the result's last digits.
    constexpr std::array<float, 18> sines{
        -5.89793E-10F, -1.0F,         -0.707106781F, -0.382683432F, -0.195090322F, -0.09801714F,
        -0.049067674F, -0.024541229F, -0.012271538F, -0.006135885F, -0.003067957F, -0.00153398F,
        -0.00076699F,  -0.000383495F, -0.000191748F, -9.58738E-05F, -4.79369E-05F, -2.39684E-05F};
    const std::size_t size = real.size();
    std::size_t reversed = size / 2;
    for (std::size_t i = 1; i + 1 < size; ++i) {
        if (i < reversed) {
            std::swap(real[i], real[reversed]);
            std::swap(imaginary[i], imaginary[reversed]);
        }
        std::size_t bit = size / 2;
        while (bit <= reversed) {
            reversed -= bit;
            bit /= 2;
        }
        reversed += bit;
    }
    std::size_t stage = 0;
    for (std::size_t half = 1; half < size; half *= 2, ++stage) {
        const float half_sine_value = sines[stage + 1];
        const float step_real = -2.0F * half_sine_value * half_sine_value;
        const float step_imaginary = sines[stage];
        float turn_real = 1.0F;
        float turn_imaginary = 0.0F;
        for (std::size_t offset = 0; offset < half; ++offset) {
            for (std::size_t i = offset; i < size; i += half * 2) {
                const std::size_t j = i + half;
                const float other_real = turn_real * real[j] - turn_imaginary * imaginary[j];
                const float other_imaginary = turn_real * imaginary[j] + turn_imaginary * real[j];
                real[j] = real[i] - other_real;
                imaginary[j] = imaginary[i] - other_imaginary;
                real[i] += other_real;
                imaginary[i] += other_imaginary;
            }
            const float before = turn_real;
            turn_real = before * step_real - turn_imaginary * step_imaginary + turn_real;
            turn_imaginary = turn_imaginary * step_real + before * step_imaginary + turn_imaginary;
        }
    }
}

} // namespace

constinit const std::array<ControllerInfo, SpectraVoice::controller_count>
    SpectraVoice::controller_info{{
        {"volume", "Volume", "", 0, 256, 128, Scaling::level, Scope::module, 1},
        {"panning", "Panning", "", 0, 256, 128, Scaling::level, Scope::voice, 2},
        {"attack", "Attack", "", 0, 512, 10, Scaling::level, Scope::module, 3},
        {"release", "Release", "", 0, 512, 512, Scaling::level, Scope::module, 4},
        {"polyphony", "Polyphony", "voices", 1, 32, 8, Scaling::numeric, Scope::module, 5},
        {"mode", "Mode", "linear/linear mono/nearest/nearest mono/cubic", 0, 4, 4, Scaling::numeric,
         Scope::module, 6},
        {"sustain", "Sustain", "off/on", 0, 1, 1, Scaling::numeric, Scope::module, 7},
        {"resolution", "Spectrum resolution", "", 0, 5, 1, Scaling::numeric, Scope::module, 8,
         true},
        {"harmonic", "Harmonic", "", 0, 15, 0, Scaling::numeric, Scope::module, 9},
        {"harmonic_frequency", "Harmonic frequency", "Hz", 0, top_frequency, 1098, Scaling::numeric,
         Scope::module, 10},
        {"harmonic_volume", "Harmonic volume", "", 0, 255, 255, Scaling::numeric, Scope::module,
         11},
        {"harmonic_width", "Harmonic width", "", 0, 255, 3, Scaling::numeric, Scope::module, 12},
        {"harmonic_type", "Harmonic type",
         "half sine/square/organ 1/2/3/4/sine/random/triangle 1/2/overtones 1/2/3/4/1+/2+/3+/4+/"
         "metal",
         0, shape_count - 1, 0, Scaling::numeric, Scope::module, 13},
        old_behaviour(old_block, "old_times", "Envelope times as before 1.9.6", 0),
        old_behaviour(old_block, "old_voices", "Voice order as before 2.1.3", 1),
        [] {
            auto info = old_behaviour(old_block, "archive", "Wave and envelope as in 1.3b", 2);
            info.needs_prepare = true;
            return info;
        }(),
    }};

void SpectraVoice::load_data(std::span<const DataBlock> blocks, std::vector<std::string>& issues) {
    // Frequencies, volumes, widths and types.
    const std::array<std::span<const std::byte>, 4> parts{
        find_data(blocks, 0), find_data(blocks, 1), find_data(blocks, 2), find_data(blocks, 3)};
    if (std::all_of(parts.begin(), parts.end(), [](const auto& part) { return part.empty(); })) {
        return;
    }
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (parts[i].size() < max_harmonics * (i == 0 ? 2 : 1)) {
            issues.emplace_back("the harmonics are damaged");
            break;
        }
    }
    for (std::size_t i = 0; i < max_harmonics; ++i) {
        auto& target = harmonics_[i];
        target.frequency = std::min(read_u16(parts[0], i * 2), top_frequency);
        target.volume = read_u8(parts[1], i);
        target.width = read_u8(parts[2], i);
        target.shape = read_u8(parts[3], i);
        if (target.shape >= shape_count) {
            if (target.volume > 0) {
                issues.push_back(std::format("harmonic type {} isn't supported; using a half sine",
                                             target.shape));
            }
            target.shape = half_sine_shape;
        }
    }
}

std::vector<std::int32_t> SpectraVoice::spectrum(std::span<const Harmonic> harmonics,
                                                 std::uint32_t size) {
    std::vector<std::int32_t> result(size / 2);
    for (std::size_t number = 0; number < harmonics.size(); ++number) {
        const auto& item = harmonics[number];
        if (item.volume > 0) {
            spread(item, number, size, [&](std::size_t index, std::int32_t level) {
                result[index] = std::max(result[index], level);
            });
        }
        if (item.shape == metal_shape) {
            fade_low_places(size, [&](std::size_t index, float factor) {
                result[index] =
                    static_cast<std::int32_t>(static_cast<float>(result[index]) * factor);
            });
        }
    }
    return result;
}

std::vector<std::int16_t> SpectraVoice::synthesize(std::uint32_t size) const {
    std::vector<float> real(size);
    std::vector<float> imaginary(size);
    Random random(0);
    for (std::size_t number = 0; number < harmonics_.size(); ++number) {
        const auto& item = harmonics_[number];
        if (item.volume == 0 && values_[as_archive] == 0) {
            continue; // In 1.3b, it still counted for the phases of the next ones.
        }
        spread(item, number, size, [&](std::size_t index, std::int32_t level) {
            const auto angle = static_cast<double>(random.next() & 127U);
            const auto part = [level](double position) {
                const auto value = static_cast<std::int32_t>(32767.0 * position);
                return static_cast<float>(value * level / 256) / 32767.0F;
            };
            imaginary[index] += part(std::sin(angle));
            real[index] += part(std::cos(angle));
        });
        if (item.shape == metal_shape) {
            fade_low_places(size, [&](std::size_t index, float factor) {
                imaginary[index] *= factor;
                real[index] *= factor;
            });
        }
    }
    for (std::size_t i = 0; i < size / 2; ++i) {
        real[size - 1 - i] = -real[i];
        imaginary[size - 1 - i] = -imaginary[i];
    }
    if (values_[as_archive] == 0) {
        real[0] = 0.0F; // Would be a constant.
    }
    transform(real, imaginary);

    float peak = 0.0F;
    for (const float value : real) {
        peak = std::max(peak, std::fabs(value));
    }
    std::vector<std::int16_t> result(size);
    if (peak > 0.0F) {
        const float scale = 1.0F / peak;
        for (std::size_t i = 0; i < size; ++i) {
            const auto value = static_cast<std::int32_t>(real[i] * scale * 32768.0F);
            result[i] = static_cast<std::int16_t>(std::clamp(value, -32767, 32767));
        }
    }
    return result;
}

void SpectraVoice::prepare(const PrepareInfo& info) {
    info_ = info;
    voices_.reset();
    start_ = 0;
    wave_ = synthesize(smallest_wave << static_cast<std::uint32_t>(values_[resolution]));
}

unsigned SpectraVoice::process(const ProcessArgs& args) noexcept {
    bool audible = false;
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) {
            const unsigned channels =
                values_[mode] == linear_mono || values_[mode] == nearest_mono ? 1 : 2;
            for (auto* output : segment.outputs) {
                std::fill_n(output, segment.frames, 0.0F);
            }
            for (auto& voice : voices_.first(values_[polyphony])) {
                if (voice.playing) {
                    audible = render(voice, segment, channels) || audible;
                }
            }
            if (channels == 1) {
                std::copy_n(segment.outputs[0], segment.frames, segment.outputs[1]);
            }
        });
    return audible ? 2 : 0;
}

void SpectraVoice::handle(const Event& event) noexcept {
    switch (event.type) {
    case EventType::note_on:
        note_on(event);
        break;
    case EventType::note_off:
        if (auto* voice = voices_.find(event.note)) {
            voice->held = false;
        }
        break;
    case EventType::pitch:
        if (auto* voice = voices_.find(event.note)) {
            voice->step = phase_step(event.value, info_.sample_rate);
        }
        break;
    case EventType::velocity:
        if (auto* voice = voices_.find(event.note)) {
            voice->velocity = event.velocity;
            update_gain(*voice);
        }
        break;
    case EventType::controller:
        set_controller(event.controller, event.value);
        if (event.controller == volume || event.controller == panning) {
            for (auto& voice : voices_.all()) {
                update_gain(voice);
            }
        } else if (event.controller >= harmonic && event.controller <= harmonic_type) {
            set_harmonic(event.controller);
        }
        break;
    case EventType::voice_controller:
        if (auto* voice = voices_.find(event.note);
            voice != nullptr && event.controller == panning) {
            voice->panning = event.value;
            update_gain(*voice);
        }
        break;
    case EventType::all_notes_off:
        for (auto& voice : voices_.all()) {
            voice.held = false;
        }
        break;
    case EventType::stop:
        for (auto& voice : voices_.all()) {
            voice.playing = false;
        }
        break;
    case EventType::sample_offset:
    case EventType::relative_offset:
        break;
    }
}

void SpectraVoice::set_harmonic(std::size_t controller) noexcept {
    auto& selected = harmonics_[static_cast<std::size_t>(values_[harmonic])];
    switch (controller) {
    case harmonic:
        values_[harmonic_frequency] = selected.frequency;
        values_[harmonic_volume] = selected.volume;
        values_[harmonic_width] = selected.width;
        values_[harmonic_type] = selected.shape;
        break;
    case harmonic_frequency:
        selected.frequency = values_[harmonic_frequency];
        break;
    case harmonic_volume:
        selected.volume = values_[harmonic_volume];
        break;
    case harmonic_width:
        selected.width = values_[harmonic_width];
        break;
    default:
        selected.shape = values_[harmonic_type];
        break;
    }
}

void SpectraVoice::note_on(const Event& event) noexcept {
    const auto count = static_cast<std::size_t>(values_[polyphony]);
    auto& voice = values_[old_voices] != 0 ? voices_.next(count) : voices_.next_released(count);
    voice = {};
    voice.note = event.note;
    voice.playing = true;
    voice.held = true;
    voice.fresh = true;
    voice.velocity = event.velocity;
    voice.panning = pan_center;
    voice.phase = std::uint64_t{start_ & (static_cast<std::uint32_t>(wave_.size()) - 1U)} << 16U;
    voice.step = phase_step(event.value, info_.sample_rate);
    start_ += start_distance;
    update_gain(voice);
}

void SpectraVoice::update_gain(Voice& voice) const noexcept {
    const std::int32_t pan =
        std::clamp(values_[panning] + voice.panning - pan_center, 0, 2 * pan_center);
    const auto gains = pan_gains(values_[volume] * voice.velocity >> 8, pan);
    for (std::size_t c = 0; c < max_channels; ++c) {
        voice.gain[c].set(gains[c], voice.fresh ? 0 : info_.smoothing_frames);
    }
}

bool SpectraVoice::render(Voice& voice, const Segment& segment, unsigned channels) noexcept {
    voice.fresh = false;
    if (values_[attack] == 0 && values_[release] == 0 && (!voice.held || values_[sustain] == 0)) {
        voice.held = false;
        voice.playing = false;
        return false;
    }
    const auto at = [wave = wave_.data(), mask = wave_.size() - 1](std::uint64_t index) {
        return std::int32_t{wave[index & mask]};
    };
    switch (values_[mode]) {
    case linear:
    case linear_mono:
        render(voice, segment, channels, [at](std::uint64_t index, std::uint32_t fraction) {
            const auto part = static_cast<std::int32_t>(fraction >> 1U);
            return (at(index) * (32767 - part) + at(index + 1) * part) >> 15;
        });
        break;
    case nearest:
    case nearest_mono:
        render(voice, segment, channels,
               [at](std::uint64_t index, std::uint32_t) { return at(index); });
        break;
    default:
        render(voice, segment, channels, [at](std::uint64_t index, std::uint32_t fraction) {
            const auto y0 = static_cast<float>(at(index - 1));
            const auto y1 = static_cast<float>(at(index));
            const auto y2 = static_cast<float>(at(index + 1));
            const auto y3 = static_cast<float>(at(index + 2));
            const float x = static_cast<float>(fraction) / 65536.0F;
            const float a = (3.0F * (y1 - y2) - y0 + y3) / 2.0F;
            const float b = 2.0F * y2 + y0 - (5.0F * y1 + y3) / 2.0F;
            const float c = (y2 - y0) / 2.0F;
            return static_cast<std::int32_t>(((a * x + b) * x + c) * x + y1);
        });
        break;
    }
    return true;
}

template <typename Read>
void SpectraVoice::render(Voice& voice, const Segment& segment, unsigned channels,
                          Read read) noexcept {
    const bool enveloped = values_[attack] != 0 || values_[release] != 0;
    const auto step_of = values_[old_times] != 0 ? envelope_step : exact_envelope_step;
    const std::uint32_t attack_step = step_of(info_.sample_rate, values_[attack]);
    const std::uint32_t release_step = step_of(info_.sample_rate, values_[release]);
    const unsigned level_shift = values_[as_archive] != 0 ? 20 : 15;
    const auto top_level = static_cast<std::int32_t>(envelope_max >> level_shift);
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        // As in the Generator, the last frame of a release is never played.
        if (enveloped && !voice.held && voice.envelope < release_step) {
            voice.playing = false;
            return;
        }
        for (unsigned c = 0; c < channels; ++c) {
            // The right channel plays the other half of the sound. Every step rounds to 16 bits.
            const std::uint64_t index = (voice.phase >> 16U) + c * (wave_.size() / 2);
            const std::int32_t sample =
                read(index, static_cast<std::uint32_t>(voice.phase & 0xFFFFU));
            auto value = static_cast<std::int32_t>(static_cast<float>(sample) *
                                                   voice.gain[c].next() / 256.0F);
            if (enveloped) {
                value =
                    value * static_cast<std::int32_t>(voice.envelope >> level_shift) / top_level;
            }
            segment.outputs[c][i] += from_int16(value);
        }
        voice.phase += voice.step;
        if (!enveloped) {
            continue;
        }
        if (voice.held) {
            voice.envelope = std::min(voice.envelope + attack_step, envelope_max);
            if (voice.envelope == envelope_max && values_[sustain] == 0) {
                voice.held = false;
            }
        } else {
            voice.envelope -= release_step;
        }
    }
}

} // namespace tracker::modules
