// Written from the SunVox manual and from measurements of the output of the SunVox 2.1.4d
// library. No SunVox code was read; see docs/drum-synth.md.

#include "modules/drum_synth.h"

#include <algorithm>

namespace tracker::modules {

constinit const std::array<ControllerInfo, DrumSynth::controller_count> DrumSynth::controller_info{{
    {"volume", "Volume", "", 0, 512, 256, Scaling::level, Scope::module, 1},
    {"panning", "Panning", "", 0, 256, 128, Scaling::level, Scope::voice, 2, false, 128},
    {"polyphony", "Polyphony", "voices", 1, 8, 4, Scaling::numeric, Scope::module, 3},
    {"bass_volume", "Bass volume", "", 0, 512, 200, Scaling::level, Scope::module, 4},
    {"bass_power", "Bass power", "", 0, 256, 256, Scaling::level, Scope::module, 5},
    {"bass_tone", "Bass tone", "", 0, 256, 64, Scaling::level, Scope::module, 6},
    {"bass_length", "Bass length", "", 0, 256, 64, Scaling::level, Scope::module, 7},
    {"hihat_volume", "Hi-hat volume", "", 0, 512, 256, Scaling::level, Scope::module, 8},
    {"hihat_length", "Hi-hat length", "", 0, 256, 64, Scaling::level, Scope::module, 9},
    {"snare_volume", "Snare volume", "", 0, 512, 256, Scaling::level, Scope::module, 10},
    {"snare_tone", "Snare tone", "", 0, 256, 128, Scaling::level, Scope::module, 11},
    {"snare_length", "Snare length", "", 0, 256, 64, Scaling::level, Scope::module, 12},
    {"bass_panning", "Bass panning", "", 0, 256, 128, Scaling::level, Scope::module, 13, false,
     128},
    {"hihat_panning", "Hi-hat panning", "", 0, 256, 128, Scaling::level, Scope::module, 14, false,
     128},
    {"snare_panning", "Snare panning", "", 0, 256, 128, Scaling::level, Scope::module, 15, false,
     128},
}};

namespace {

constexpr std::int32_t notes_per_kit = 12;
constexpr std::int32_t highest_note = 119;
constexpr std::int32_t first_hihat = 4; ///< E.
constexpr std::int32_t first_snare = 7; ///< G.
/// A snare drum's filter never closes further.
constexpr float lowest_frequency = 100.0F / 32768;

/// Frames of the click that starts each of the four bass drums.
constexpr std::array<std::int32_t, 4> clicks{8, 58, 208, 408};

/// A corner of an envelope: the time in frames at a length of 64, and the level there.
struct Point {
    std::int32_t time;
    float level;
};

/// Straight lines between corners. Two corners at the same time make a step.
struct Shape {
    std::array<Point, 4> points;
    std::size_t count;
};

constexpr std::array<Shape, 10> hihat_shapes{{
    {{{{0, 0.0F}, {2500, 1.0F}}}, 2},
    {{{{0, 1.0F}, {2500, 1.0F}, {2500, 1.0F / 32}, {7500, 0.0F}}}, 4},
    {{{{0, 1.0F}, {500, 0.0F}, {500, 1.0F}, {1000, 0.0F}}}, 4},
    {{{{0, 1.0F}, {1500, 0.25F}, {26500, 0.0F}}}, 3},
    {{{{0, 1.0F}, {2500, 0.5F}, {17500, 0.0F}}}, 3},
    {{{{0, 0.0F}, {1000, 1.0F}, {2000, 0.0F}}}, 3},
    {{{{0, 0.0F}, {45000, 1.0F}, {46000, 0.0F}}}, 3},
    {{{{0, 1.0F}, {1000, 0.0F}, {2000, 1.0F}, {3000, 0.0F}}}, 4},
    {{{{0, 1.0F}, {1000, 0.0F}, {2000, 1.0F / 3}, {3000, 0.0F}}}, 4},
    {{{{0, 1.0F}, {1000, 0.0F}, {2000, 1.0F / 6}, {3000, 0.0F}}}, 4},
}};

constexpr std::array<Shape, 10> snare_shapes{{
    {{{{0, 1.0F}, {4000, 1.0F}, {4000, 5.0F / 32}, {19000, 0.0F}}}, 4},
    {{{{0, 1.0F}, {5000, 0.0F}}}, 2},
    {{{{0, 1.0F}, {2500, 0.0F}, {8500, 0.625F}, {16000, 0.0F}}}, 4},
    {{{{0, 1.0F}, {2500, 0.0F}, {5000, 0.625F}, {7500, 0.0F}}}, 4},
    {{{{0, 1.0F}, {5000, 0.5F}, {17500, 0.0F}}}, 3},
    {{{{0, 1.0F}, {5000, 0.5F}, {17500, 0.0F}}}, 3},
    {{{{0, 1.0F}, {2500, 5.0F / 32}, {17500, 0.0F}}}, 3},
    {{{{0, 0.0F}, {2500, 1.0F}, {5000, 0.0F}}}, 3},
    {{{{0, 1.0F}, {1000, 0.0F}, {1000, 1.0F}, {2000, 0.0F}}}, 4},
    {{{{0, 1.0F}, {2000, 1.0F}, {2000, 0.0F}}}, 3},
}};

/// A time of a shape, for a length controller and a drum that is shorter than its kit.
[[nodiscard]] constexpr std::int32_t scaled(std::int32_t time, std::int32_t scale,
                                            std::int32_t divisor) noexcept {
    return static_cast<std::int32_t>(std::int64_t{time} * scale / (64 * divisor));
}

[[nodiscard]] float level_at(const Shape& shape, std::int32_t time, std::int32_t scale,
                             std::int32_t divisor) noexcept {
    for (std::size_t i = 1; i < shape.count; ++i) {
        const std::int32_t end = scaled(shape.points[i].time, scale, divisor);
        if (time < end) {
            const std::int32_t start = scaled(shape.points[i - 1].time, scale, divisor);
            const float from = shape.points[i - 1].level;
            return from + (shape.points[i].level - from) * static_cast<float>(time - start) /
                              static_cast<float>(end - start);
        }
    }
    return 0.0F;
}

[[nodiscard]] float white(Random& random) noexcept {
    return from_int16(static_cast<std::int32_t>(random.below(65536)) - 32768);
}

/// 1 falling to 0 over `length` frames, and 0 from there on.
[[nodiscard]] float falling(std::int32_t time, std::int32_t length) noexcept {
    return time < length ? static_cast<float>(length - time) / static_cast<float>(length) : 0.0F;
}

} // namespace

void DrumSynth::prepare(const PrepareInfo& info) {
    info_ = info;
    voices_.reset();
}

unsigned DrumSynth::process(const ProcessArgs& args) noexcept {
    bool audible = false;
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) {
            for (auto* output : segment.outputs) {
                std::fill_n(output, segment.frames, 0.0F);
            }
            for (auto& voice : voices_.first(values_[polyphony])) {
                if (voice.playing) {
                    render(voice, segment);
                    audible = true;
                }
            }
        });
    return audible ? 2 : 0;
}

void DrumSynth::handle(const Event& event) noexcept {
    switch (event.type) {
    case EventType::note_on:
        note_on(event);
        break;
    case EventType::velocity:
        if (auto* voice = voices_.find(event.note)) {
            voice->velocity = event.velocity;
            update_gain(*voice);
        }
        break;
    case EventType::controller:
        // Only volume and panning reach a drum that is already sounding.
        set_controller(event.controller, event.value);
        for (auto& voice : voices_.all()) {
            update_gain(voice);
        }
        break;
    case EventType::voice_controller:
        if (auto* voice = voices_.find(event.note);
            voice != nullptr && event.controller == panning) {
            voice->own_panning = event.value;
            update_gain(*voice);
        }
        break;
    case EventType::all_notes_off:
    case EventType::stop:
        for (auto& voice : voices_.all()) {
            voice.playing = false;
        }
        break;
    case EventType::note_off: // Drums sound to their end.
    case EventType::pitch:
    case EventType::sample_offset:
    case EventType::relative_offset:
        break;
    }
}

void DrumSynth::note_on(const Event& event) noexcept {
    // The nearest note, so that a module's finetune doesn't change the drum.
    const std::int32_t note = std::clamp((pitch_base + 128 - event.value) / 256, 0, highest_note);
    const std::int32_t key = note % notes_per_kit;
    auto& voice = voices_.next(static_cast<std::size_t>(values_[polyphony]));
    voice = {};
    voice.note = event.note;
    voice.playing = true;
    voice.fresh = true;
    voice.velocity = event.velocity;
    voice.kit = static_cast<std::uint8_t>(note / notes_per_kit);
    if (key < first_hihat) {
        voice.drum = Drum::bass;
        voice.variant = static_cast<std::uint8_t>(key);
        voice.amplitude = static_cast<float>(values_[bass_volume]) / 256.0F;
        start_bass(voice);
    } else {
        const bool hihat = key < first_snare;
        voice.drum = hihat ? Drum::hihat : Drum::snare;
        voice.variant = static_cast<std::uint8_t>(key - (hihat ? first_hihat : first_snare));
        voice.amplitude = static_cast<float>(values_[hihat ? hihat_volume : snare_volume]) / 256.0F;
        start_noise(voice);
    }
    for (std::size_t i = 1; i < voice.around.size(); ++i) {
        voice.around[i] = make_frame(voice);
    }
    update_gain(voice);
}

void DrumSynth::start_bass(Voice& voice) const noexcept {
    Bass& bass = voice.bass;
    const std::int32_t kit = voice.kit;
    const std::int32_t tone = values_[bass_tone];
    const std::int32_t scale = values_[bass_length];
    std::int32_t decay = 6000;
    std::int32_t length = 6000;
    bass.tone = tone * tone * 4000 >> 16;
    bass.start = 32768;
    if (kit < 4) {
        constexpr std::array<std::int64_t, 4> starts{10000, 0, 5000, 32768};
        bass.start = starts[static_cast<std::size_t>(kit)];
        bass.body = 400 + bass.tone;
        bass.sweep = bass.body;
        decay = 3000;
        length = 3000;
    } else if (kit < 7) {
        bass.body = 200 + bass.tone;
        bass.fall = std::int64_t{20} * (kit - 4);
        bass.sweep = bass.body - bass.fall;
        length = kit == 5 ? 4500 : 6000;
    } else if (kit < 9) {
        bass.body = 400 + 2 * bass.tone;
        bass.fall = bass.tone;
        bass.sweep = 400 + bass.tone;
    } else {
        bass.body = 20 + (std::int64_t{tone} * tone * 32748 >> 16);
        bass.start = bass.body;
        bass.sweep = bass.body;
        decay = 10000;
        length = 10000;
    }
    bass.click = clicks[voice.variant];
    bass.scale = scale;
    bass.decay = std::max(scaled(decay, scale, 1), 1);
    bass.length = scaled(length, scale, 1);
    bass.short_length = scaled(3000, scale, 1);
    bass.power = values_[bass_power];
    bass.band = 32768;
    voice.total = bass.click + bass.length + 1;
}

void DrumSynth::start_noise(Voice& voice) const noexcept {
    Noise& noise = voice.noise;
    const bool hihat = voice.drum == Drum::hihat;
    const Shape& shape = (hihat ? hihat_shapes : snare_shapes)[voice.kit];
    noise.scale = values_[hihat ? hihat_length : snare_length];
    // The third hi-hat is the second one, four times as short.
    noise.divisor = hihat && voice.variant == 2 ? 4 : 1;
    // Every hit sounds the same. A# and B have noise of their own.
    const std::uint32_t stream = !hihat && voice.variant >= 3 ? voice.variant - 2U : 0U;
    noise.random = Random(mix_bits(info_.seed + stream));
    const std::int64_t tone = values_[snare_tone];
    noise.frequency = from_int16(static_cast<std::int32_t>(100 + (tone * tone * 11000 >> 15)));
    // The third snare drum, A, is damped twice as much as the others.
    noise.damping = from_int16(voice.variant == 2 ? 40000 : 20000);
    voice.total = scaled(shape.points[shape.count - 1].time, noise.scale, noise.divisor) + 1;
}

void DrumSynth::update_gain(Voice& voice) const noexcept {
    const std::size_t of_drum = voice.drum == Drum::bass    ? bass_panning
                                : voice.drum == Drum::hihat ? hihat_panning
                                                            : snare_panning;
    const std::int32_t position =
        std::clamp(values_[panning] + voice.own_panning + values_[of_drum] - 2 * pan_center, 0,
                   2 * pan_center);
    const auto gains = pan_gains(values_[volume] * voice.velocity >> 8, position);
    for (std::size_t c = 0; c < max_channels; ++c) {
        voice.gain[c].set(gains[c], voice.fresh ? 0 : info_.smoothing_frames);
    }
}

float DrumSynth::make_frame(Voice& voice) noexcept {
    if (voice.made >= voice.total) {
        ++voice.made;
        return 0.0F;
    }
    const float frame = voice.drum == Drum::bass ? bass_frame(voice) : noise_frame(voice);
    ++voice.made;
    return frame * voice.amplitude;
}

float DrumSynth::bass_frame(Voice& voice) noexcept {
    Bass& bass = voice.bass;
    const std::int32_t i = voice.made;
    const std::int32_t after = i - bass.click;

    std::int64_t frequency = 0;
    if (after < 0) {
        frequency = (bass.start * -after + bass.body * i) / bass.click;
    } else if (voice.kit == 5 && after >= bass.short_length) {
        // The sixth kit turns upwards at the end.
        frequency = 90 + bass.tone / 2 +
                    (1240 + 13 * bass.tone) * (after - bass.short_length) * 64 /
                        (std::int64_t{6000} * std::max(bass.scale, 1));
    } else {
        frequency = bass.sweep * (bass.decay - after) / bass.decay;
        if (after < bass.short_length) {
            frequency += bass.fall * (bass.short_length - after) / bass.short_length;
        }
    }
    if (i > 0) {
        bass.band -= frequency * bass.low >> 15;
    }
    bass.low += frequency * bass.band >> 15;

    // Two envelopes, which "power" crossfades: a short one and a long one.
    const std::int32_t time = std::max(after, 0);
    const float whole = falling(time, bass.length);
    float weak = 0.0F;
    float strong = whole;
    if (voice.kit == 9) {
        weak = falling(time, scaled(5000, bass.scale, 1));
    } else if (voice.kit >= 4) {
        weak = 0.5F * falling(time, bass.short_length);
        if (voice.kit == 8) {
            weak *= 0.634F;
            strong = 0.634F * whole;
        } else if (bass.length > bass.short_length) {
            strong = std::clamp(static_cast<float>(bass.length - time) /
                                    static_cast<float>(bass.length - bass.short_length),
                                0.0F, 1.0F);
        }
    }
    const float power = static_cast<float>(bass.power) / 256.0F;
    float level = weak + (strong - weak) * power;
    if (after < 0) {
        // During the click, the level moves to where the envelope starts.
        const float from = voice.kit == 6 ? 0.0F : 1.0F;
        level = from + (level - from) * static_cast<float>(i) / static_cast<float>(bass.click);
    }
    return static_cast<float>(bass.low) / 32768.0F * level;
}

float DrumSynth::noise_frame(Voice& voice) noexcept {
    Noise& noise = voice.noise;
    const bool hihat = voice.drum == Drum::hihat;
    const Shape& shape = (hihat ? hihat_shapes : snare_shapes)[voice.kit];
    const float level = level_at(shape, voice.made, noise.scale, noise.divisor);
    const float input = white(noise.random);
    if (hihat) {
        const float first = (input - noise.previous) * 0.5F;
        noise.previous = input;
        const float second = (first - noise.difference) * 0.5F;
        noise.difference = first;
        return level * (voice.variant == 0 ? first : second);
    }
    // A snare drum's filter follows an envelope: in most kits that of the volume, in the sixth
    // and seventh none, and in the tenth that of the ninth.
    float opening = level;
    if (voice.kit == 5 || voice.kit == 6) {
        opening = 1.0F;
    } else if (voice.kit == 9) {
        opening = level_at(snare_shapes[8], voice.made, noise.scale, noise.divisor);
    }
    const float frequency = std::max(noise.frequency * opening, lowest_frequency);
    const float high = input - noise.low - noise.damping * noise.band;
    noise.band = without_denormals(noise.band + frequency * high);
    noise.low = without_denormals(noise.low + frequency * noise.band);
    // The second snare drum, G#, is what passes above the frequency; the others what is near it.
    return level * (voice.variant == 1 ? high : noise.band);
}

void DrumSynth::render(Voice& voice, const Segment& segment) const noexcept {
    voice.fresh = false;
    constexpr unsigned fraction_bits = 16;
    constexpr std::uint32_t one = 1U << fraction_bits;
    const std::uint32_t step = (drum_rate << fraction_bits) / info_.sample_rate;
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        // `made` is four frames ahead of the first one in `around`.
        if (voice.made - 4 >= voice.total) {
            voice.playing = false;
            return;
        }
        const float sample =
            spline(voice.around, static_cast<float>(voice.position) / static_cast<float>(one));
        for (std::size_t c = 0; c < max_channels; ++c) {
            segment.outputs[c][i] += sample * voice.gain[c].next() / 256.0F;
        }
        for (voice.position += step; voice.position >= one; voice.position -= one) {
            auto& around = voice.around;
            around = {around[1], around[2], around[3], make_frame(voice)};
        }
    }
}

} // namespace tracker::modules
