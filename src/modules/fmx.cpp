// Written from the user manual and the output of SunVox 2.1.4d; see docs/fmx.md.

#include "modules/fmx.h"

#include "modules/frequency.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

namespace tracker::modules {

namespace {

constexpr std::int32_t one = envelope_one;
constexpr float full = static_cast<float>(one);
constexpr std::uint32_t cycle = 1U << 24U; ///< Of an operator's phase.
constexpr float cycle_length = static_cast<float>(cycle);
constexpr std::uint32_t fraction_bits = 16; ///< Of a phase, below the place in the waveform.
constexpr std::uint32_t phase_unit = cycle / 32768;
constexpr float self_modulation_cycles = 8.0F; ///< What the highest setting adds.
constexpr std::int32_t no_constant_pitch = 8192;
/// From a note to the one that takes its voice: 32 frames at 44100 Hz.
constexpr std::uint32_t fade_steps_per_second = 44100 * 1024;
constexpr float noise_hertz = 44100.0F; ///< With the highest noise filter but one.
constexpr std::uint32_t captures_per_second = 50;
constexpr std::int32_t neutral = 128; ///< Of the scalings, which SunVox stores from 0 to 256.

enum Channels : std::uint8_t { mono, stereo };
enum Capture : std::uint8_t { no_capture, single_cycle, continuous };
enum Smooth : std::uint8_t { no_smoothing, soft_restart, softer_restart, volume_only };
enum WaveNumber : std::uint8_t {
    custom,
    triangle,
    triangle_cubed,
    saw,
    saw_cubed,
    square,
    sine,
    half_sine,
    absolute_sine,
    sine_cubed
};
enum Modulation : std::uint8_t {
    phase,
    frequency,
    multiply,
    add,
    subtract,
    minimum,
    maximum,
    bitwise_and,
    bitwise_xor,
    phase_plus,
    smaller, ///< The one that is closer to zero.
    larger,
};

constexpr std::string_view wave_names = "custom/triangle/triangle ^ 3/saw/saw ^ 3/square/sine/"
                                        "half sine/absolute sine/sine ^ 3";
constexpr std::string_view modulation_names =
    "phase/frequency/amplitude/addition/subtraction/minimum/maximum/bitwise AND/bitwise XOR/"
    "phase+/smaller amplitude/larger amplitude";
// Bit 0 of the setting is the output, and bit n the operator 6 - n.
constexpr std::string_view targets_1 =
    "none/out/5/5 + out/4/4 + out/4 + 5/4 + 5 + out/3/3 + out/3 + 5/3 + 5 + out/3 + 4/"
    "3 + 4 + out/3 + 4 + 5/3 + 4 + 5 + out/2/2 + out/2 + 5/2 + 5 + out/2 + 4/2 + 4 + out/"
    "2 + 4 + 5/2 + 4 + 5 + out/2 + 3/2 + 3 + out/2 + 3 + 5/2 + 3 + 5 + out/2 + 3 + 4/"
    "2 + 3 + 4 + out/2 + 3 + 4 + 5/2 + 3 + 4 + 5 + out";
constexpr std::string_view targets_2 =
    "none/out/5/5 + out/4/4 + out/4 + 5/4 + 5 + out/3/3 + out/3 + 5/3 + 5 + out/3 + 4/"
    "3 + 4 + out/3 + 4 + 5/3 + 4 + 5 + out";
constexpr std::string_view targets_3 = "none/out/5/5 + out/4/4 + out/4 + 5/4 + 5 + out";
constexpr std::string_view targets_4 = "none/out/5/5 + out";

/// The settings that each operator has. Their IDs and names get its number.
struct OperatorSetting {
    std::string_view id;
    std::string_view name;
    std::string_view unit;
    std::int32_t max = 0;
    std::int32_t initial = 0;
    Scaling scaling = Scaling::level;
    std::int32_t zero = 0;
};

constexpr std::array operator_settings{
    OperatorSetting{"volume", "Volume", "", one, one},
    OperatorSetting{"attack", "Attack", "ms", 10000, 100},
    OperatorSetting{"decay", "Decay", "ms", 10000, 100},
    OperatorSetting{"sustain_level", "Sustain level", "", one, one / 2},
    OperatorSetting{"release", "Release", "ms", 10000, 100},
    OperatorSetting{"attack_curve", "Attack curve", envelope_curve_names, envelope_curves - 1, 0,
                    Scaling::numeric},
    OperatorSetting{"decay_curve", "Decay curve", envelope_curve_names, envelope_curves - 1, 0,
                    Scaling::numeric},
    OperatorSetting{"release_curve", "Release curve", envelope_curve_names, envelope_curves - 1, 0,
                    Scaling::numeric},
    OperatorSetting{"sustain", "Sustain", "off/on/repeat", 2, EnvelopeSettings::hold,
                    Scaling::numeric},
    OperatorSetting{"pedal", "Sustain pedal", "off/on", 1, 0, Scaling::numeric},
    OperatorSetting{"envelope_scaling", "Envelope scaling per key", "", 256, neutral,
                    Scaling::level, neutral},
    OperatorSetting{"volume_scaling", "Volume scaling per key", "", 256, neutral, Scaling::level,
                    neutral},
    OperatorSetting{"velocity", "Velocity sensitivity", "", 256, neutral + 64, Scaling::level,
                    neutral},
    OperatorSetting{"waveform", "Waveform", wave_names, 9, sine, Scaling::numeric},
    OperatorSetting{"noise", "Noise", "", one, 0},
    OperatorSetting{"phase", "Phase", "", one, 0},
    OperatorSetting{"multiplier", "Freq multiply", "1/1000", 32000, 1000},
    OperatorSetting{"constant_pitch", "Constant pitch", "semitone/64", 16384, no_constant_pitch,
                    Scaling::level, no_constant_pitch},
    OperatorSetting{"self_modulation", "Self-modulation", "", one, 0},
    OperatorSetting{"feedback", "Feedback", "", one, 0},
    OperatorSetting{"modulation", "Modulation type", modulation_names, 11, 0, Scaling::numeric},
    OperatorSetting{"output", "Output mode", "", 0, 0, Scaling::numeric},
};

struct Texts {
    std::array<char, 24> id{};
    std::array<char, 32> name{};
    std::size_t id_size = 0;
    std::size_t name_size = 0;
};

/// Such as "attack_1" and "1 Attack".
constexpr auto operator_texts = [] {
    std::array<std::array<Texts, Fmx::operators>, operator_settings.size()> result{};
    for (std::size_t s = 0; s < operator_settings.size(); ++s) {
        for (std::size_t op = 0; op < Fmx::operators; ++op) {
            auto& texts = result[s][op];
            const char digit = static_cast<char>('1' + op);
            for (const char c : operator_settings[s].id) {
                texts.id[texts.id_size++] = c;
            }
            texts.id[texts.id_size++] = '_';
            texts.id[texts.id_size++] = digit;
            texts.name[texts.name_size++] = digit;
            texts.name[texts.name_size++] = ' ';
            for (const char c : operator_settings[s].name) {
                texts.name[texts.name_size++] = c;
            }
        }
    }
    return result;
}();

constexpr std::array<ControllerInfo, Fmx::controller_count> make_controllers() {
    std::array<ControllerInfo, Fmx::controller_count> result{{
        {"volume", "Volume", "", 0, one, one / 2},
        {"panning", "Panning", "", 0, 2 * pan_center, pan_center, Scaling::level, Scope::voice, 0,
         false, pan_center},
        {"rate", "Sample rate", "8000/11025/16000/22050/32000/44100/native", 0, 6, 5,
         Scaling::numeric},
        {"polyphony", "Polyphony", "", 1, Fmx::max_voices, 4, Scaling::numeric},
        {"channels", "Channels", "mono/stereo", 0, 1, mono, Scaling::numeric},
        {"input_operator", "Input -> Operator #", "", 0, Fmx::operators, 0, Scaling::numeric},
        {"input_wave", "Input -> Custom waveform", "off/single cycle/continuous", 0, 2, 0,
         Scaling::numeric},
        {"smooth", "ADSR smooth transitions",
         "off/restart + volume/restart (smoother) + volume/volume", 0, 3, softer_restart,
         Scaling::numeric},
        {"noise_filter", "Noise filter (32768 - OFF)", "", 0, one, one},
    }};
    constexpr std::array<std::string_view, 4> targets{targets_1, targets_2, targets_3, targets_4};
    std::size_t at = Fmx::op_volume;
    for (std::size_t s = 0; s < operator_settings.size(); ++s) {
        const bool output = s + 1 == operator_settings.size();
        for (std::size_t op = 0; op < Fmx::operators - (output ? 1 : 0); ++op) {
            const auto& from = operator_settings[s];
            const auto& texts = operator_texts[s][op];
            auto& info = result[at++];
            info.id = {texts.id.data(), texts.id_size};
            info.name = {texts.name.data(), texts.name_size};
            info.unit = output ? targets[op] : from.unit;
            info.max = output ? (32 >> op) - 1 : from.max;
            info.initial = output && op == 3 ? 2 : from.initial;
            info.scaling = from.scaling;
            info.zero = from.zero;
        }
    }
    result[at] = {"envelope_gain", "Envelope gain", "1/1000", 0, 8000, 1000};
    for (std::size_t i = 0; i <= at; ++i) {
        result[i].sunvox_number = static_cast<std::uint8_t>(i + 1);
    }
    result[Fmx::old_voices] =
        old_behaviour(Fmx::old_block, "old_voices", "Voice order as before 2.1.3", 0);
    return result;
}

constexpr std::int32_t times(std::int32_t a, std::int32_t b) noexcept {
    return static_cast<std::int32_t>(std::int64_t{a} * b >> 15U);
}
constexpr std::int32_t between(std::int32_t from, std::int32_t to, std::int32_t part,
                               std::int32_t whole) noexcept {
    return (from * (whole - part) + to * part) / whole;
}
constexpr std::int32_t squared_often(std::int32_t x, std::int32_t times_squared) noexcept {
    for (std::int32_t i = 0; i < times_squared; ++i) {
        x = times(x, x);
    }
    return x;
}

/// What a scaling per key makes of a value, from 0 to 32768. Between the settings 16, 32, 48 and so
/// on it goes in straight lines, and each of these doubles the slope.
constexpr std::int32_t key_scale(std::int32_t setting, std::int32_t key) noexcept {
    const std::int32_t amount = setting < neutral ? neutral - setting : setting - neutral;
    if (amount == 0) {
        return one;
    }
    const std::int32_t distance = std::clamp(setting < neutral ? 128 - key : key, 0, 128);
    const std::int32_t base = one - distance * distance * 2;
    const std::int32_t step = amount / 16;
    const std::int32_t low = step == 0 ? one : squared_often(base, step - 1);
    return amount % 16 == 0 ? low : between(low, squared_often(base, step), amount % 16, 16);
}

/// The same for the velocity, from 0 to 256.
constexpr std::int32_t velocity_scale(std::int32_t setting, std::int32_t velocity) noexcept {
    const std::int32_t amount = setting < neutral ? neutral - setting : setting - neutral;
    const std::int32_t x = (setting < neutral ? max_velocity - velocity : velocity) * 128;
    const std::array<std::int32_t, 5> heights{one, one - squared_often(one - x, 2), x,
                                              squared_often(x, 2), squared_often(x, 3)};
    const auto step = static_cast<std::size_t>(amount / 32);
    return amount % 32 == 0 ? heights[step]
                            : between(heights[step], heights[step + 1], amount % 32, 32);
}

float to_int16_and_back(std::int32_t value) noexcept {
    return static_cast<float>(static_cast<std::int16_t>(value)) / full;
}
std::int32_t to_int16(float value) noexcept {
    return static_cast<std::int32_t>(std::clamp(value * full, -full, full - 1.0F));
}

float read_wave(const float* wave, std::uint32_t phase) noexcept {
    const std::uint32_t place = (phase & (cycle - 1)) >> fraction_bits;
    const float part = static_cast<float>(phase & 0xFFFFU) / 65536.0F;
    return wave[place] * (1.0F - part) + wave[place + 1] * part;
}

/// From -1 to 1.
float random_sample(Random& random) noexcept {
    return static_cast<float>(random.below(65536)) / full - 1.0F;
}

/// The curve through the two points in the middle, at `x` from 0 to 1 between them.
float through(const std::array<float, 4>& points, float x) noexcept {
    const float a = 3.0F * (points[1] - points[2]) + points[3] - points[0];
    const float b = 2.0F * points[0] - 5.0F * points[1] + 4.0F * points[2] - points[3];
    const float c = points[2] - points[0];
    return points[1] + 0.5F * x * (c + x * (b + x * a));
}

/// An offset of a phase. Wraps around, however large the value is.
std::uint32_t to_phase(float cycles) noexcept {
    constexpr float most = 1.0e6F;
    return static_cast<std::uint32_t>(
        static_cast<std::int64_t>(std::clamp(cycles, -most, most) * cycle_length));
}

} // namespace

constinit const std::array<ControllerInfo, Fmx::controller_count> Fmx::controller_info =
    make_controllers();

Fmx::Fmx() {
    for (std::size_t i = 0; i < wave_size; ++i) {
        const float x = static_cast<float>(i) / wave_size;
        const float t = x < 0.25F ? 4.0F * x : x < 0.75F ? 2.0F - 4.0F * x : 4.0F * x - 4.0F;
        const float s = x < 0.5F ? 2.0F * x : 2.0F * x - 2.0F;
        const auto wave = static_cast<float>(std::sin(2.0 * std::numbers::pi * double{x}));
        waves_[triangle][i] = t;
        waves_[triangle_cubed][i] = t * t * t;
        waves_[saw][i] = s;
        waves_[saw_cubed][i] = s * s * s;
        waves_[square][i] = x < 0.5F ? 1.0F : -1.0F;
        waves_[sine][i] = wave;
        waves_[half_sine][i] = x < 0.5F ? wave : 0.0F;
        waves_[absolute_sine][i] = std::fabs(wave);
        waves_[sine_cubed][i] = wave * wave * wave;
    }
    for (auto& wave : waves_) {
        wave[wave_size] = wave[0];
    }
}

void Fmx::load_data(std::span<const DataBlock> blocks, std::vector<std::string>& issues) {
    const auto bytes = find_data(blocks, 0);
    if (bytes.empty()) {
        return;
    }
    if (bytes.size() < wave_size * sizeof(float)) {
        issues.emplace_back("the custom waveform is damaged");
        return;
    }
    for (std::size_t i = 0; i < wave_size; ++i) {
        const auto value = std::bit_cast<float>(read_u32(bytes, i * sizeof(float)));
        // NaN fails the comparison too.
        waves_[custom][i] = std::fabs(value) <= 16.0F ? value : 0.0F;
    }
    waves_[custom][wave_size] = waves_[custom][0];
}

void Fmx::prepare(const PrepareInfo& info) {
    info_ = info;
    voices_.reset();
    random_ = Random{info.seed};
    share_ = smoothing_share(info.sample_rate);
    volume_.set(values_[volume]);
    captured_.assign(std::max(info.sample_rate / captures_per_second, 4U), 0.0F);
    captured_count_ = 0;
    captured_used_ = false;
    history_ = {};
    update_rate();
}

unsigned Fmx::process(const ProcessArgs& args) noexcept {
    bool heard = false;
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) {
            // A new waveform counts from the frame after its last one.
            for (std::uint32_t done = 0; done < segment.frames;) {
                Segment part = segment;
                for (std::size_t c = 0; c < max_channels; ++c) {
                    part.inputs[c] += done;
                    part.outputs[c] += done;
                }
                part.frames = capture(part.inputs[0], segment.frames - done);
                heard = render(part) || heard;
                use_captured();
                done += part.frames;
            }
            if (values_[smooth] == no_smoothing) {
                volume_.set(values_[volume]);
            }
            for (std::uint32_t i = 0; i < segment.frames; ++i) {
                const float gain = volume_.next(values_[volume], share_);
                segment.outputs[0][i] *= gain;
                segment.outputs[1][i] *= gain;
            }
        });
    return heard ? 2 : 0;
}

void Fmx::update_rate() noexcept {
    constexpr std::array<std::uint32_t, 6> rates{8000, 11025, 16000, 22050, 32000, 44100};
    const auto chosen = static_cast<std::size_t>(values_[rate]);
    rate_ = chosen < rates.size() ? std::min(rates[chosen], info_.sample_rate) : info_.sample_rate;
    fade_step_ = static_cast<std::int32_t>(fade_steps_per_second / rate_);
    own_share_ = smoothing_share(rate_);
    position_ = info_.sample_rate - rate_; // The next frame of the output is one of the voices.
}

std::uint32_t Fmx::capture(const float* input, std::uint32_t frames) noexcept {
    if (values_[input_wave] == no_capture || captured_count_ == captured_.size()) {
        return frames;
    }
    const auto taken =
        std::min(frames, static_cast<std::uint32_t>(captured_.size() - captured_count_));
    std::copy_n(input, taken, captured_.begin() + static_cast<std::ptrdiff_t>(captured_count_));
    captured_count_ += taken;
    return taken;
}

void Fmx::use_captured() noexcept {
    if (values_[input_wave] == no_capture || captured_count_ < captured_.size() || captured_used_) {
        return;
    }
    // The second half fades into the first, so that the cycle has no step at its end.
    const std::size_t half = captured_.size() / 2;
    const auto read = [&](std::size_t start, std::size_t place) {
        const std::size_t at = place * half / wave_size;
        const float part =
            static_cast<float>(place * half % wave_size) / static_cast<float>(wave_size);
        const float next = captured_[std::min(start + at + 1, captured_.size() - 1)];
        return captured_[start + at] * (1.0F - part) + next * part;
    };
    auto& wave = waves_[custom];
    for (std::size_t k = 0; k < wave_size; ++k) {
        const float share = static_cast<float>(k) / static_cast<float>(wave_size);
        wave[k] = read(half, k) * (1.0F - share) + read(0, k) * share;
    }
    wave[wave_size] = wave[0];
    if (values_[input_wave] == continuous) {
        captured_count_ = 0;
    } else {
        captured_used_ = true; // Until the controller changes.
    }
}

bool Fmx::render(const Segment& segment) noexcept {
    const std::uint32_t output_rate = info_.sample_rate;
    if (rate_ == output_rate) {
        return render_voices(segment.inputs[0], segment.outputs, segment.frames);
    }
    bool heard = false;
    for (std::uint32_t done = 0; done < segment.frames;) {
        const std::uint32_t frames = std::min(segment.frames - done, chunk);
        std::uint32_t needed = 0;
        std::uint32_t position = position_;
        for (std::uint32_t i = 0; i < frames; ++i) {
            position += rate_;
            if (position >= output_rate) {
                position -= output_rate;
                input_[needed++] = segment.inputs[0][done + i];
            }
        }
        heard = render_voices(input_.data(), {buffer_[0].data(), buffer_[1].data()}, needed) ||
                heard || history_ != decltype(history_){};
        std::uint32_t used = 0;
        for (std::uint32_t i = 0; i < frames; ++i) {
            position_ += rate_;
            const bool next = position_ >= output_rate;
            position_ -= next ? output_rate : 0;
            const float part = static_cast<float>(position_) / static_cast<float>(output_rate);
            for (std::size_t c = 0; c < max_channels; ++c) {
                auto& points = history_[c];
                if (next) {
                    points = {points[1], points[2], points[3], buffer_[c][used]};
                }
                segment.outputs[c][done + i] = through(points, part);
            }
            used += next ? 1 : 0;
        }
        done += frames;
    }
    return heard;
}

bool Fmx::render_voices(const float* input, const std::array<float*, max_channels>& to,
                        std::uint32_t frames) noexcept {
    for (auto* const channel : to) {
        std::fill_n(channel, frames, 0.0F);
    }
    bool any = false;
    for (auto& voice : voices_.first(values_[polyphony])) {
        if (voice.playing) {
            render_voice(voice, input, to, frames);
            any = true;
        }
    }
    return any;
}

void Fmx::handle(const Event& event) noexcept {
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
        }
        break;
    case EventType::velocity:
        if (auto* voice = voices_.find(event.note)) {
            voice->velocity = event.velocity;
        }
        break;
    case EventType::controller:
        set_controller(event.controller, event.value);
        if (event.controller == rate) {
            update_rate();
        } else if (event.controller == input_wave) {
            captured_count_ = 0;
            captured_used_ = false;
        }
        break;
    case EventType::voice_controller:
        if (auto* voice = voices_.find(event.note);
            voice != nullptr && event.controller == panning) {
            voice->panning = std::clamp(event.value, 0, 2 * pan_center);
        }
        break;
    case EventType::all_notes_off:
        for (auto& voice : voices_.all()) {
            release_voice(voice);
        }
        break;
    case EventType::stop:
        for (auto& voice : voices_.all()) {
            voice = {};
        }
        history_ = {};
        break;
    case EventType::sample_offset:
    case EventType::relative_offset:
        if (auto* voice = voices_.find(event.note)) {
            for (auto& state : voice->ops) {
                state.phase = phase_of(event) * phase_unit;
            }
        }
        break;
    }
}

void Fmx::note_on(const Event& event) noexcept {
    if (history_ == decltype(history_){} &&
        std::ranges::none_of(voices_.all(), [](const Voice& other) { return other.playing; })) {
        volume_.set(values_[volume]);
    }
    const auto count = static_cast<std::size_t>(values_[polyphony]);
    auto& voice = values_[old_voices] != 0 ? voices_.next(count) : voices_.next_released(count);
    voice.fade_left = 0;
    const bool continues = voice.playing;
    if (continues) {
        // Without an attack, SunVox has no fade.
        const std::uint32_t used = used_operators();
        for (std::size_t op = 0; op < operators; ++op) {
            if ((used >> op & 1U) != 0 && setting(op_attack, op) != 0) {
                voice.fade_left = one;
                voice.fade_from = voice.last;
            }
        }
    }
    const std::uint64_t high = random_.below(~0U);
    voice.random = Random{high << 32U | random_.below(~0U)};
    voice.note = event.note;
    voice.playing = true;
    voice.held = true;
    voice.velocity = event.velocity;
    voice.key = event.key;
    voice.pitch = event.value;
    voice.panning = pan_center;
    const auto sides = sides_of(voice);
    for (std::size_t c = 0; c < max_channels; ++c) {
        voice.sides[c].set(sides[c]);
    }
    const std::int32_t mode = values_[smooth];
    for (std::size_t op = 0; op < operators; ++op) {
        auto& state = voice.ops[op];
        state.phase = 0;
        state.last = 0.0F;
        state.enveloped = 0.0F;
        state.noise_place = 0.0F;
        for (auto& point : state.noise) {
            point = random_sample(voice.random);
        }
        state.waits_for_pedal = false;
        if (!continues) {
            state.envelope.clear();
        }
        if (state.envelope.level() <= 0.0F) {
            state.gain.set(gain_of(voice, op));
        }
        state.envelope.start(envelope_of(voice, op), mode == soft_restart ? EnvelopeSettings::soft
                                                     : mode == softer_restart
                                                         ? EnvelopeSettings::softer
                                                         : EnvelopeSettings::hard);
    }
}

std::array<std::int32_t, max_channels> Fmx::sides_of(const Voice& voice) const noexcept {
    const std::int32_t place =
        std::clamp(values_[panning] + voice.panning - pan_center, 0, 2 * pan_center);
    auto sides = pan_gains(one, place);
    if (values_[channels] == mono) {
        sides[1] = sides[0]; // SunVox takes the left channel for both.
    }
    return sides;
}

void Fmx::release_voice(Voice& voice) noexcept {
    if (!voice.held) {
        return;
    }
    voice.held = false;
    for (std::size_t op = 0; op < operators; ++op) {
        auto& state = voice.ops[op];
        if (setting(op_pedal, op) != 0) {
            state.waits_for_pedal = true;
        } else {
            state.envelope.begin_release();
        }
    }
}

/// Bit 0 is the output, and bit n is operator 6 - n.
std::uint32_t Fmx::targets_of(std::size_t op) const noexcept {
    return op + 1 == operators ? 1U : static_cast<std::uint32_t>(setting(op_output, op));
}

std::uint32_t Fmx::used_operators() const noexcept {
    std::uint32_t used = 0;
    for (std::size_t op = operators; op-- > 0;) {
        const std::uint32_t targets = targets_of(op);
        bool reaches = (targets & 1U) != 0;
        for (std::size_t target = op + 1; target < operators; ++target) {
            reaches = reaches ||
                      ((targets >> (operators - target) & 1U) != 0 && (used >> target & 1U) != 0);
        }
        used |= (reaches ? 1U : 0U) << op;
    }
    return used;
}

EnvelopeSettings Fmx::envelope_of(const Voice& voice, std::size_t op) const noexcept {
    const std::int32_t scale = key_scale(setting(op_envelope_scaling, op), voice.key);
    const auto step = [&](std::size_t time) {
        return envelope_phase_step(rate_, times(setting(time, op), scale));
    };
    return {.attack_step = step(op_attack),
            .decay_step = step(op_decay),
            .release_step = step(op_release),
            .sustain_level = setting(op_sustain_level, op),
            .attack_curve = setting(op_attack_curve, op),
            .decay_curve = setting(op_decay_curve, op),
            .release_curve = setting(op_release_curve, op),
            .sustain = setting(op_sustain, op)};
}

std::int32_t Fmx::gain_of(const Voice& voice, std::size_t op) const noexcept {
    // The order matters, as each step rounds down.
    const std::int32_t scale = times(
        times(setting(op_volume, op), velocity_scale(setting(op_velocity, op), voice.velocity)),
        key_scale(setting(op_volume_scaling, op), voice.key));
    return scale * values_[envelope_gain] / 1000;
}

Fmx::Settings Fmx::settings_of(const Voice& voice, std::size_t op) const noexcept {
    Settings result;
    result.envelope = envelope_of(voice, op);
    result.wave = waves_[static_cast<std::size_t>(setting(op_wave, op))].data();

    const std::int32_t constant = setting(op_constant_pitch, op);
    const std::int32_t pitch = constant == no_constant_pitch
                                   ? voice.pitch
                                   : pitch_base - (constant - no_constant_pitch) * 4;
    // 256 eighths of a step are a cycle.
    const std::uint64_t step = (eighth_steps_per_second(pitch / 4) << fraction_bits) / rate_;
    result.step = static_cast<std::uint32_t>(
        step * static_cast<std::uint32_t>(setting(op_multiplier, op)) / 1000);
    result.phase = static_cast<std::uint32_t>(setting(op_phase, op)) * phase_unit;

    result.gain = gain_of(voice, op);
    result.noise = static_cast<float>(setting(op_noise, op)) / full;
    if (values_[noise_filter] < one) {
        const float share = static_cast<float>(values_[noise_filter]) / full;
        result.noise_step = std::min(share * share * noise_hertz / static_cast<float>(rate_), 1.0F);
    }
    result.self =
        static_cast<float>(setting(op_self_modulation, op)) / full * self_modulation_cycles;
    result.feedback = static_cast<float>(setting(op_feedback, op)) / full;
    result.modulation = setting(op_modulation, op);
    result.targets = targets_of(op);
    result.stopped = !voice.held && !voice.ops[op].waits_for_pedal;
    result.takes_input = values_[input_operator] == static_cast<std::int32_t>(op) + 1;
    return result;
}

float Fmx::next_noise(Operator& state, Random& random, float step) noexcept {
    if (step >= 1.0F) {
        return random_sample(random);
    }
    // SunVox's filter isn't one: the noise has fewer points, and a curve goes through them.
    const float value = through(state.noise, state.noise_place);
    state.noise_place += step;
    if (state.noise_place >= 1.0F) {
        state.noise_place -= 1.0F;
        state.noise = {state.noise[1], state.noise[2], state.noise[3], random_sample(random)};
    }
    return value;
}

void Fmx::render_voice(Voice& voice, const float* input, const std::array<float*, max_channels>& to,
                       std::uint32_t frames) noexcept {
    std::array<Settings, operators> settings;
    std::array<bool, operators> silent{};
    for (std::size_t op = 0; op < operators; ++op) {
        settings[op] = settings_of(voice, op);
        // Without anything that modulates it, bitwise XOR doesn't round to 16 bits either.
        bool modulated = settings[op].takes_input;
        for (std::size_t from = 0; from < op; ++from) {
            modulated = modulated ||
                        (!silent[from] && (settings[from].targets >> (operators - op) & 1U) != 0);
        }
        const std::int32_t type = settings[op].modulation;
        silent[op] = !modulated && (type == multiply || type == bitwise_and || type == smaller);
        if (!modulated && type == bitwise_xor) {
            settings[op].modulation = add;
        }
    }
    const bool abrupt = values_[smooth] == no_smoothing;
    const auto sides = sides_of(voice);

    for (std::uint32_t i = 0; i < frames && voice.playing; ++i) {
        std::array<float, operators> inputs{};
        float sum = 0.0F;
        bool active = false;
        for (std::size_t op = 0; op < operators; ++op) {
            const Settings& with = settings[op];
            Operator& state = voice.ops[op];
            float in = inputs[op];
            if (with.takes_input) {
                in += input[i];
            }
            bool repeated = false;
            const float level = state.envelope.next(with.envelope, with.stopped, repeated) / full;
            if (abrupt || repeated) {
                state.gain.set(with.gain);
            }
            const float envelope = level * state.gain.next(with.gain, own_share_);
            active = active || ((with.targets & 1U) != 0 && state.envelope.active());

            const bool plus = with.modulation == phase_plus;
            std::uint32_t at = state.phase + with.phase;
            std::uint32_t step = with.step;
            const float back = with.feedback * (plus ? state.enveloped : state.last);
            if (with.modulation == phase || plus) {
                at += to_phase(in + back);
            } else if (with.modulation == frequency) {
                step = static_cast<std::uint32_t>(
                    static_cast<std::int64_t>(static_cast<float>(step) * (1.0F + in + back)));
            }
            if (with.self != 0.0F) {
                at += to_phase(read_wave(with.wave, at) * with.self * (plus ? envelope : 1.0F));
            }
            float value = read_wave(with.wave, at);
            if (with.noise != 0.0F) {
                value += with.noise * next_noise(state, voice.random, with.noise_step);
            }
            state.phase += step;

            switch (with.modulation) {
            case multiply:
                value *= in;
                break;
            case add:
                value += in;
                break;
            case subtract:
                value = in - value;
                break;
            case minimum:
                value = std::min(value, in);
                break;
            case maximum:
                value = std::max(value, in);
                break;
            case bitwise_and:
                value = to_int16_and_back(to_int16(value) & to_int16(in));
                break;
            case bitwise_xor:
                value = to_int16_and_back(to_int16(value) ^ to_int16(in));
                break;
            case smaller:
                value = std::fabs(in) < std::fabs(value) ? in : value;
                break;
            case larger:
                value = std::fabs(in) > std::fabs(value) ? in : value;
                break;
            default:
                break;
            }
            state.last = value;
            value *= envelope;
            state.enveloped = value;
            if ((with.targets & 1U) != 0) {
                sum += value;
            }
            for (std::size_t target = op + 1; target < operators; ++target) {
                if ((with.targets >> (operators - target) & 1U) != 0) {
                    inputs[target] += value;
                }
            }
        }
        if (voice.fade_left > 0) {
            const float old = static_cast<float>(voice.fade_left) / full;
            sum = voice.fade_from * old + sum * (1.0F - old);
            voice.fade_left -= fade_step_;
        }
        voice.last = sum;
        for (std::size_t c = 0; c < max_channels; ++c) {
            to[c][i] += sum * voice.sides[c].next(sides[c], own_share_);
        }
        voice.playing = active;
    }
}

} // namespace tracker::modules
