// Written from the user manual and the output of SunVox 2.1.4d; see docs/analog-generator.md. The
// pink noise filter is Paul Kellet's, as published on musicdsp.org.

#include "modules/analog_generator.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace tracker::modules {

namespace {

constexpr double whole_cycle = 4294967296.0;
constexpr double reference_rate = 44100.0; ///< Envelope speeds were measured at this rate.
constexpr double full_scale = 32768.0;
constexpr std::uint32_t filter_step = 64;
constexpr double filter_reference = 14000.0; ///< Where the exponential frequency meets the plain.
/// The filter is unstable above this.
constexpr double highest_coefficient = 0.9975;
/// A low-pass or band-pass filter whose cutoff is 0 doesn't hold its output: that fades by this
/// much each frame. The other types keep what is in them.
constexpr float closed_filter_decay = 255.0F / 256.0F;

constexpr ControllerInfo option_info(std::string_view id, std::string_view name,
                                     std::uint8_t number) {
    // The option with automation number 0x7F is the first byte of block 1.
    return {id,
            name,
            "off/on",
            0,
            1,
            0,
            Scaling::numeric,
            Scope::module,
            number,
            false,
            0,
            {1, static_cast<std::uint8_t>(0x7F - number), 0, 1}};
}

[[nodiscard]] double fraction(std::uint64_t phase) noexcept {
    return static_cast<double>(phase & 0xFFFFFFFFU) / whole_cycle;
}

/// How much of a note's level or filter frequency is left on high keys.
[[nodiscard]] double key_scale(double key) noexcept {
    return std::clamp((127.4 - key) / 120.0, 0.0, 1.0);
}

[[nodiscard]] double key_of(std::int32_t pitch) noexcept { return (pitch_base - pitch) / 256.0; }

/// Triangle and saw go through two cycles for each cycle of the other waveforms.
[[nodiscard]] bool doubled(std::int32_t wave) noexcept {
    return wave == AnalogGenerator::triangle || wave == AnalogGenerator::saw;
}

/// A sample is the average of the waveform over its frame, which keeps aliasing down. These are
/// the integrals from the start of a cycle; all waveforms average to zero.
[[nodiscard]] double saw_integral(double t) noexcept { return t - t * t; }
[[nodiscard]] double triangle_integral(double t) noexcept {
    return t < 0.5 ? t - 2.0 * t * t : 2.0 * t * t - 3.0 * t + 1.0;
}
[[nodiscard]] double square_integral(double t, double duty) noexcept {
    return t < duty ? 2.0 * (1.0 - duty) * t : 2.0 * duty * (1.0 - t);
}

/// The value of a row of steps, 32 to a cycle, over a frame.
template <typename Value>
[[nodiscard]] float stepped(std::uint64_t phase, double step, Value value) noexcept {
    const std::uint64_t end = phase + static_cast<std::uint64_t>(step);
    const std::uint64_t first = phase >> 27U;
    const std::uint64_t last = end >> 27U;
    if (first == last) {
        return value(first);
    }
    const double share =
        static_cast<double>(end - (last << 27U)) / std::max(step, 1.0); // Of the last step.
    return static_cast<float>(value(first) + (value(last) - value(first)) * std::min(share, 1.0));
}

/// A Catmull-Rom curve through the same steps.
template <typename Value> [[nodiscard]] float curved(std::uint64_t phase, Value value) noexcept {
    const std::uint64_t at = phase >> 27U;
    const float t = static_cast<float>(phase & 0x7FFFFFFU) / 134217728.0F;
    const float p0 = value(at - 1);
    const float p1 = value(at);
    const float p2 = value(at + 1);
    const float p3 = value(at + 2);
    return p1 +
           0.5F * t *
               (p2 - p0 +
                t * (2.0F * p0 - 5.0F * p1 + 4.0F * p2 - p3 + t * (3.0F * (p1 - p2) + p3 - p0)));
}

[[nodiscard]] float uniform(Random& random) noexcept {
    return static_cast<float>(random.below(65536)) / 32768.0F - 1.0F;
}

[[nodiscard]] std::int32_t to_int16(float value) noexcept {
    return static_cast<std::int32_t>(std::clamp(value * 32767.0F, -32768.0F, 32767.0F));
}

[[nodiscard]] float mix(std::int32_t mode, float a, float b) noexcept {
    switch (mode) {
    case 0:
        return a + b;
    case 1:
        return a - b;
    case 2:
        return a * b;
    case 3:
        return std::min(a, b);
    case 4:
        return std::max(a, b);
    case 5:
        return from_int16(to_int16(a) & to_int16(b));
    case 6:
        return from_int16(to_int16(a) ^ to_int16(b));
    case 7:
        return std::fabs(a) < std::fabs(b) ? a : b;
    default:
        return std::fabs(a) > std::fabs(b) ? a : b;
    }
}

} // namespace

constinit const std::array<ControllerInfo, AnalogGenerator::controller_count>
    AnalogGenerator::controller_info{{
        {"volume", "Volume", "", 0, 256, 80, Scaling::level, Scope::voice, 1},
        {"waveform", "Waveform",
         "triangle/saw/square/noise/drawn/sine/half sine/abs sine/drawn spline/noise spline/"
         "white/pink/red/blue/violet/grey/harmonics",
         0, 16, 0, Scaling::numeric, Scope::voice, 2},
        {"panning", "Panning", "", 0, 256, 128, Scaling::level, Scope::voice, 3},
        {"attack", "Attack", "", 0, 256, 0, Scaling::level, Scope::module, 4},
        {"release", "Release", "", 0, 256, 0, Scaling::level, Scope::module, 5},
        {"sustain", "Sustain", "off/on", 0, 1, 1, Scaling::numeric, Scope::module, 6},
        {"exponential_envelope", "Exponential envelope", "off/on", 0, 1, 1, Scaling::numeric,
         Scope::module, 7},
        {"duty_cycle", "Duty cycle", "", 0, 1024, 512, Scaling::level, Scope::voice, 8},
        {"osc2", "Osc2", "", 0, 2000, 1000, Scaling::level, Scope::module, 9, false, 1000},
        {"filter", "Filter", "off/LP 12/HP 12/BP 12/BR 12/LP 24/HP 24/BP 24/BR 24", 0, 8, 0,
         Scaling::numeric, Scope::voice, 10},
        {"filter_frequency", "Filter frequency", "Hz", 0, 14000, 14000, Scaling::level,
         Scope::voice, 11},
        {"filter_resonance", "Filter resonance", "", 0, 1530, 0, Scaling::level, Scope::voice, 12},
        {"filter_exponential", "Filter exponential frequency", "off/on", 0, 1, 1, Scaling::numeric,
         Scope::module, 13},
        {"filter_attack", "Filter attack", "", 0, 256, 0, Scaling::level, Scope::module, 14},
        {"filter_release", "Filter release", "", 0, 256, 0, Scaling::level, Scope::module, 15},
        {"filter_envelope", "Filter envelope", "off/no sustain/sustain", 0, 2, 0, Scaling::numeric,
         Scope::module, 16},
        {"polyphony", "Polyphony", "voices", 1, 32, 16, Scaling::numeric, Scope::module, 17},
        {"mode", "Mode", "HQ/HQ mono/LQ/LQ mono", 0, 3, 1, Scaling::numeric, Scope::module, 18},
        {"noise", "Noise", "", 0, 256, 0, Scaling::level, Scope::module, 19},
        {"osc2_volume", "Osc2 volume", "", 0, 32768, 32768, Scaling::level, Scope::module, 20},
        {"osc2_mode", "Osc2 mode", "add/sub/mul/min/max/and/xor/min abs/max abs", 0, 8, 0,
         Scaling::numeric, Scope::module, 21},
        {"osc2_phase", "Osc2 phase", "", 0, 32768, 0, Scaling::level, Scope::module, 22},
        option_info("envelope_key_scaling", "Envelope time scaling per key", 0x7F),
        option_info("filter_envelope_key_scaling", "Filter envelope time scaling per key", 0x7E),
        option_info("volume_key_scaling", "Volume scaling per key", 0x7D),
        option_info("frequency_key_scaling", "Filter frequency scaling per key", 0x7C),
        option_info("frequency_velocity", "Velocity sets filter frequency", 0x7B),
        option_info("half_frequency", "Frequency / 2", 0x7A),
        option_info("smooth_frequency", "Smooth frequency change", 0x79),
        option_info("reverse_key_scaling", "Reverse filter frequency scaling", 0x78),
        option_info("retain_phase", "Retain phase", 0x77),
        option_info("random_phase", "Random phase", 0x76),
        option_info("note_frequency", "Filter frequency = note frequency", 0x75),
        option_info("resonance_velocity", "Velocity sets filter resonance", 0x74),
        option_info("true_zero", "True zero attack and release", 0x73),
        option_info("always_osc2", "Always play Osc2", 0x71),
        option_info("accurate_frequency", "Accurate frequency (always on here)", 0x72),
        old_behaviour(old_block, "old_voices", "Voice order as before 2.1.3", 0),
    }};

AnalogGenerator::AnalogGenerator() noexcept : drawn_(default_drawing) {}

void AnalogGenerator::load_data(std::span<const DataBlock> blocks,
                                std::vector<std::string>& issues) {
    const auto bytes = find_data(blocks, 0);
    if (bytes.size() >= drawn_size) {
        for (std::size_t i = 0; i < drawn_size; ++i) {
            drawn_[i] = static_cast<std::int8_t>(read_i8(bytes, i));
        }
    } else if (!bytes.empty()) {
        issues.emplace_back("the drawn waveform is damaged");
    }
}

void AnalogGenerator::prepare(const PrepareInfo& info) {
    info_ = info;
    voices_.reset();
    notes_ = 0;
    // The same drawing gives the strength of each harmonic, as its fourth power with its sign.
    tables_.assign(drawn_size, {});
    std::array<float, table_size> sum{};
    for (std::size_t h = 0; h < drawn_size; ++h) {
        const float value = static_cast<float>(drawn_[h]) / 128.0F;
        const float strength = value * value * value * std::fabs(value);
        for (std::size_t i = 0; i < table_size; ++i) {
            sum[i] += strength * static_cast<float>(std::sin(
                                     2.0 * std::numbers::pi *
                                     static_cast<double>((h + 1) * i % table_size) / table_size));
        }
        tables_[h] = sum;
    }
}

double AnalogGenerator::step_for(std::int32_t pitch) const noexcept {
    // Pitch 0 is 1024 times the lowest note's frequency.
    constexpr double lowest = 16.333984375;
    double frequency = lowest * std::exp2((pitch_base - pitch) / 3072.0);
    if (values_[half_frequency] != 0) {
        frequency /= 2.0;
    }
    return std::clamp(frequency / info_.sample_rate, 0.0, 0.5) * whole_cycle;
}

double AnalogGenerator::envelope_speed(std::int32_t setting, std::int32_t pitch,
                                       bool scaled) const noexcept {
    double value = setting;
    if (scaled) {
        value -= std::max(key_of(pitch) - 40.0, 0.0) * (512.0 - value) / 512.0;
        value = std::max(value, 0.0);
    }
    const double root = value <= 64.0 ? 22.0 - value / 4.0 : 8.0 - value / 32.0;
    return std::max(root * root, 1.0 / 32.0) / full_scale * reference_rate / info_.sample_rate;
}

/// One frame of an envelope. `attack_speed` and `release_speed` are changes per frame, and 2 or
/// more is at once.
void AnalogGenerator::advance(Envelope& envelope, double attack_speed, double release_speed,
                              bool sustained) const noexcept {
    switch (envelope.stage) {
    case Stage::attack:
        envelope.level += attack_speed;
        if (envelope.level >= 1.0) {
            envelope.level = 1.0;
            envelope.stage = sustained ? Stage::hold : Stage::release;
        }
        break;
    case Stage::release:
        envelope.level -= release_speed;
        if (envelope.level <= 0.0) {
            envelope.level = 0.0;
            envelope.stage = Stage::done;
        }
        break;
    case Stage::hold:
        if (!sustained) {
            envelope.stage = Stage::release;
        }
        break;
    case Stage::done:
        break;
    }
}

void AnalogGenerator::note_on(const Event& event) noexcept {
    const auto count = static_cast<std::size_t>(values_[polyphony]);
    auto& voice = values_[old_voices] != 0 ? voices_.next(count) : voices_.next_released(count);
    const std::uint64_t old_phase = voice.phase;
    voice = {};
    voice.note = event.note;
    voice.playing = true;
    voice.held = true;
    voice.fresh = true;
    voice.velocity = event.velocity;
    voice.pitch = event.value;
    voice.random = Random(mix_bits(info_.seed + ++notes_));
    voice.colour[0].random = Random(mix_bits(info_.seed ^ notes_ << 20U));
    voice.colour[1].random = Random(mix_bits(info_.seed ^ notes_ << 40U));
    if (values_[random_phase] != 0) {
        voice.phase = voice.random.below(0xFFFFFFFF);
    } else if (values_[retain_phase] != 0) {
        voice.phase = old_phase;
    }
    voice.phase2 = voice.phase;
    voice.step = step_for(event.value);
    voice.target_step = voice.step;
    voice.envelope.stage = Stage::attack;
    if (values_[attack] == 0 && values_[true_zero] != 0) {
        voice.envelope.level = 1.0;
        voice.envelope.stage = values_[sustain] != 0 ? Stage::hold : Stage::release;
    }
    voice.filter_envelope.stage = Stage::attack;
    update_gain(voice);
}

void AnalogGenerator::release_voice(Voice& voice) const noexcept {
    voice.held = false;
    if (voice.envelope.stage != Stage::done) {
        voice.envelope.stage = Stage::release;
    }
    if (voice.filter_envelope.stage != Stage::done) {
        voice.filter_envelope.stage = Stage::release;
    }
}

void AnalogGenerator::update_gain(Voice& voice) const noexcept {
    const double key = key_of(voice.pitch);
    // High notes fade out, to nothing about three octaves below the top.
    const double fade = std::clamp(std::floor(255.5 - (key - 81.0) * 7.893), 0.0, 256.0) / 256.0;
    double level =
        values_[volume] / 256.0 * voice.own_volume / 256.0 * voice.velocity / max_velocity * fade;
    if (values_[volume_key_scaling] != 0) {
        level *= key_scale(key);
    }
    const std::int32_t pan =
        std::clamp(values_[panning] + voice.own_panning - pan_center, 0, 2 * pan_center);
    const auto gains = pan_gains(static_cast<std::int32_t>(std::lround(level * 65536.0)), pan);
    for (std::size_t c = 0; c < max_channels; ++c) {
        voice.gain[c].set(gains[c], voice.fresh ? 0 : info_.smoothing_frames);
    }
}

void AnalogGenerator::update_filter(Voice& voice) const noexcept {
    const std::int32_t envelope_mode = values_[filter_envelope];
    double envelope = 1.0;
    if (envelope_mode != 0) {
        const bool scaled = values_[filter_envelope_key_scaling] != 0;
        const double attack_speed = envelope_speed(values_[filter_attack], voice.pitch, scaled);
        const double release_speed = envelope_speed(values_[filter_release], voice.pitch, scaled);
        // Once for the whole step. What is left of it after the attack is lost.
        advance(voice.filter_envelope, attack_speed * filter_step, release_speed * filter_step,
                envelope_mode == 2);
        // SunVox closes the filter as soon as next to nothing is left.
        if (voice.filter_envelope.stage == Stage::release &&
            voice.filter_envelope.level < 1.0 / 512.0) {
            voice.filter_envelope = {Stage::done, 0.0};
        }
        envelope = voice.filter_envelope.level;
    }
    const double key = key_of(voice.pitch);
    const double velocity = static_cast<double>(voice.velocity) / max_velocity;
    double frequency = 0.0;
    if (values_[note_frequency] != 0) {
        const std::int32_t wave =
            voice.own_waveform == follow ? values_[waveform] : voice.own_waveform;
        frequency = voice.step / whole_cycle * info_.sample_rate * (doubled(wave) ? 2.0 : 1.0);
    } else {
        frequency = voice.own_frequency == follow ? values_[filter_frequency] : voice.own_frequency;
        if (values_[frequency_key_scaling] != 0) {
            frequency *= key_scale(key);
        }
        if (values_[reverse_key_scaling] != 0) {
            frequency *= std::clamp((key + 7.4) / 120.0, 0.0, 1.0);
        }
    }
    if (values_[frequency_velocity] != 0) {
        frequency *= velocity;
    }
    frequency *= envelope;
    if (values_[filter_exponential] != 0 && values_[note_frequency] == 0) {
        frequency = frequency * frequency / filter_reference;
    }
    voice.cutoff = static_cast<float>(
        std::min(std::numbers::pi * frequency / info_.sample_rate, highest_coefficient));
    double resonance =
        voice.own_resonance == follow ? values_[filter_resonance] : voice.own_resonance;
    if (values_[resonance_velocity] != 0) {
        resonance *= velocity;
    }
    voice.damping = static_cast<float>((1536.0 - resonance) / 1024.0);
}

void AnalogGenerator::handle(const Event& event, const Timing& timing) noexcept {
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
            voice->pitch = event.value;
            voice->target_step = step_for(event.value);
            voice->glide =
                values_[smooth_frequency] != 0 ? std::max(timing.tick_length / 256, 1U) : 0;
            if (voice->glide == 0) {
                voice->step = voice->target_step;
            } else {
                voice->step_change = (voice->target_step - voice->step) / voice->glide;
            }
            update_gain(*voice);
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
        if (event.controller == volume || event.controller == panning ||
            event.controller == volume_key_scaling) {
            for (auto& voice : voices_.all()) {
                update_gain(voice);
            }
        }
        break;
    case EventType::voice_controller:
        handle_voice(event);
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
    case EventType::sample_offset:
    case EventType::relative_offset:
        if (auto* voice = voices_.find(event.note)) {
            const std::int32_t wave =
                voice->own_waveform == follow ? values_[waveform] : voice->own_waveform;
            // An absolute sine repeats after half a cycle. SunVox takes 32 of the 32768 parts for a
            // whole cycle of the harmonics.
            const bool half = doubled(wave) || wave == absolute_sine;
            const std::uint64_t place =
                wave == harmonics ? phase_of(event) % 32U * 1024U : phase_of(event);
            voice->phase = place << (half ? 16U : 17U);
            voice->phase2 = voice->phase;
        }
        break;
    }
}

void AnalogGenerator::handle_voice(const Event& event) noexcept {
    auto* voice = voices_.find(event.note);
    if (voice == nullptr || event.controller >= controller_count) {
        return;
    }
    const auto& info = controller_info[event.controller];
    const std::int32_t value = std::clamp(event.value, info.min, info.max);
    switch (event.controller) {
    case volume:
        voice->own_volume = value;
        update_gain(*voice);
        break;
    case panning:
        voice->own_panning = value;
        update_gain(*voice);
        break;
    case waveform:
        voice->own_waveform = value;
        break;
    case duty_cycle:
        voice->own_duty = value;
        break;
    case filter:
        voice->own_filter = value;
        break;
    case filter_frequency:
        voice->own_frequency = value;
        break;
    case filter_resonance:
        voice->own_resonance = value;
        break;
    default:
        break;
    }
}

float AnalogGenerator::oscillator(std::int32_t wave, std::uint64_t phase, double step, float duty,
                                  NoiseState& colour) const noexcept {
    // Triangle and saw go through two cycles for each of the others.
    const auto average = [&](int cycles, auto integral) {
        const double width = std::max(cycles * step / whole_cycle, 1.0e-9);
        const double from = fraction(phase * static_cast<std::uint64_t>(cycles));
        const double to = from + width;
        return static_cast<float>((integral(to - std::floor(to)) - integral(from)) / width);
    };
    const auto drawn_value = [this](std::uint64_t at) {
        return static_cast<float>(drawn_[at % drawn_size]) / 128.0F;
    };
    const auto noise_value = [this](std::uint64_t at) {
        return info_.noise ? static_cast<float>((*info_.noise)[at % info_.noise->size()]) / 128.0F
                           : 0.0F;
    };
    switch (wave) {
    case triangle:
        return average(2, triangle_integral);
    case saw:
        return average(2, saw_integral);
    case square:
        return average(1,
                       [duty](double t) { return square_integral(t, static_cast<double>(duty)); });
    case sampled_noise:
        return stepped(phase, step, noise_value);
    case drawn:
        return stepped(phase, step, drawn_value);
    case sine:
        return static_cast<float>(std::sin(2.0 * std::numbers::pi * fraction(phase)));
    case half_sine:
        return static_cast<float>(
            std::max(std::sin(2.0 * std::numbers::pi * fraction(phase)), 0.0) - 42.0 / 128.0);
    case absolute_sine:
        return static_cast<float>(std::fabs(std::sin(2.0 * std::numbers::pi * fraction(phase))) -
                                  81.0 / 128.0);
    case drawn_spline:
        return curved(phase, drawn_value);
    case noise_spline:
        return curved(phase, noise_value);
    case harmonics: {
        // Only the harmonics below half the sample rate.
        const auto most = static_cast<std::size_t>(
            std::min(whole_cycle / 2.0 / std::max(step, 1.0), double{drawn_size}));
        if (most == 0 || tables_.empty()) {
            return 0.0F;
        }
        const auto& table = tables_[most - 1];
        const std::size_t at = phase >> 22U & (table_size - 1);
        const float part = static_cast<float>(phase & 0x3FFFFFU) / 4194304.0F;
        return table[at] + (table[(at + 1) % table_size] - table[at]) * part;
    }
    default:
        break;
    }
    // The coloured noises. Their levels are close to SunVox's.
    auto& memory = colour.memory;
    const float white_value = uniform(colour.random);
    const auto pink_value = [&] {
        memory[0] = 0.99765F * memory[0] + white_value * 0.0990460F;
        memory[1] = 0.96300F * memory[1] + white_value * 0.2965164F;
        memory[2] = 0.57000F * memory[2] + white_value * 1.0526913F;
        return (memory[0] + memory[1] + memory[2] + white_value * 0.1848F) * 0.235F;
    };
    switch (wave) {
    case white:
        return white_value;
    case pink:
        return pink_value();
    case red:
        memory[0] = without_denormals(0.998F * memory[0] + white_value * 0.0266F);
        return std::clamp(memory[0], -1.0F, 1.0F);
    case blue: {
        const float previous = memory[0] + memory[1] + memory[2];
        const float value = pink_value();
        return (value - (previous * 0.235F)) * 2.2F;
    }
    case violet: {
        const float value = (white_value - memory[0]) * 0.5F;
        memory[0] = white_value;
        return value;
    }
    default: { // Grey: more at both ends.
        memory[0] = without_denormals(0.995F * memory[0] + white_value * 0.04F);
        const float value = memory[0] + (white_value - memory[1]) * 0.55F;
        memory[1] = white_value;
        return value * 0.92F;
    }
    }
}

void AnalogGenerator::render(Voice& voice, const Segment& segment) noexcept {
    voice.fresh = false;
    const std::int32_t wave = voice.own_waveform == follow ? values_[waveform] : voice.own_waveform;
    const float duty =
        static_cast<float>(voice.own_duty == follow ? values_[duty_cycle] : voice.own_duty) /
        1024.0F;
    const std::int32_t type = voice.own_filter == follow ? values_[filter] : voice.own_filter;
    const std::int32_t output = type == 0 ? 0 : (type - 1) % 4;
    const int stages = type > 4 ? 2 : 1;
    const std::int32_t detune = values_[osc2] - 1000;
    const bool second = detune != 0 || values_[always_osc2] != 0;
    const double detune_ratio = std::exp2(detune / 768.0); // 64 to the semitone.
    const float second_level = static_cast<float>(values_[osc2_volume]) / 32768.0F;
    const float noise_level = static_cast<float>(values_[noise]) / 256.0F;
    const unsigned channels = values_[mode] % 2 == 0 ? 2 : 1;
    // The second oscillator's phase is in cycles of the waveform.
    const std::uint64_t offset = static_cast<std::uint64_t>(values_[osc2_phase])
                                 << (doubled(wave) ? 16U : 17U);
    const bool scaled = values_[envelope_key_scaling] != 0;
    const double attack_speed = values_[attack] == 0 && values_[true_zero] != 0
                                    ? 2.0
                                    : envelope_speed(values_[attack], voice.pitch, scaled);
    const double release_speed = values_[release] == 0 && values_[true_zero] != 0
                                     ? 2.0
                                     : envelope_speed(values_[release], voice.pitch, scaled);

    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        // With true zero, a release of 0 leaves nothing to play.
        if (voice.envelope.stage == Stage::done ||
            (voice.envelope.stage == Stage::release && release_speed >= 1.0)) {
            voice.playing = false;
            return;
        }
        if (voice.glide > 0) {
            --voice.glide;
            voice.step = voice.glide == 0 ? voice.target_step : voice.step + voice.step_change;
        }
        float value = oscillator(wave, voice.phase, voice.step, duty, voice.colour[0]);
        const double step2 = std::min(voice.step * detune_ratio, whole_cycle / 2.0);
        if (second) {
            const float other =
                oscillator(wave, voice.phase2 + offset, step2, duty, voice.colour[1]);
            value = mix(values_[osc2_mode], value, other * second_level);
        }
        if (noise_level != 0.0F) {
            value += uniform(voice.random) * noise_level;
        }
        if (voice.age % filter_step == 0) {
            update_filter(voice);
        }
        ++voice.age;
        if (type != 0) {
            for (int s = 0; s < stages; ++s) {
                auto& state = voice.filter[static_cast<std::size_t>(s)];
                // Only one stage of a 24 dB filter resonates.
                const float damping = s == 0 ? voice.damping : 1.5F;
                const auto read = [&] {
                    switch (output) {
                    case 0:
                        return state.low;
                    case 1:
                        return state.high;
                    case 2:
                        return state.band;
                    default:
                        return state.low + state.high;
                    }
                };
                if (voice.cutoff == 0.0F && (output == 0 || output == 2)) {
                    float& held = output == 0 ? state.low : state.band;
                    held = without_denormals(held * closed_filter_decay);
                }
                const auto run = [&] {
                    state.low = without_denormals(state.low + voice.cutoff * state.band);
                    state.high = value - state.low - damping * state.band;
                    state.band = without_denormals(state.band + voice.cutoff * state.high);
                };
                // The filter runs twice for each frame, and gives the average of the states
                // around the frame's start.
                const float before = read();
                run();
                const float after = read();
                run();
                value = (before + after) * 0.5F;
            }
        }
        float level = static_cast<float>(voice.envelope.level);
        if (values_[exponential_envelope] != 0) {
            level *= level;
        }
        for (unsigned c = 0; c < channels; ++c) {
            segment.outputs[c][i] += value * level * voice.gain[c].next() / 65536.0F;
        }
        voice.phase += static_cast<std::uint64_t>(voice.step);
        voice.phase2 += static_cast<std::uint64_t>(step2);
        advance(voice.envelope, attack_speed, release_speed, values_[sustain] != 0);
    }
}

unsigned AnalogGenerator::process(const ProcessArgs& args) noexcept {
    bool audible = false;
    for_each_segment(
        args, [&](const Event& event) { handle(event, args.timing); },
        [&](const Segment& segment) {
            for (auto* output : segment.outputs) {
                std::fill_n(output, segment.frames, 0.0F);
            }
            for (auto& voice : voices_.first(values_[polyphony])) {
                if (voice.playing) {
                    audible = true;
                    render(voice, segment);
                }
            }
            if (values_[mode] % 2 != 0) {
                std::copy_n(segment.outputs[0], segment.frames, segment.outputs[1]);
            }
        });
    return audible ? 2 : 0;
}

} // namespace tracker::modules
