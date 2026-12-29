#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"
#include "modules/random.h"

#include <array>
#include <cstdint>

namespace tracker::modules {

/// A drum machine. Every octave is a kit of its own, and the note picks the drum: four bass
/// drums, three hi-hats and five snare drums. See docs/drum-synth.md.
class DrumSynth final : public BasicModule<DrumSynth, 15> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "drum_synth",
        .name = "DrumSynth",
        .sunvox_type = "DrumSynth",
        .version = 1,
        .category = Category::synth,
        .audio_inputs = 0,
        .audio_outputs = 2,
        .accepts_notes = true,
    };

    enum Controller : std::uint8_t {
        volume,
        panning,
        polyphony,
        bass_volume,
        bass_power,
        bass_tone,
        bass_length,
        hihat_volume,
        hihat_length,
        snare_volume,
        snare_tone,
        snare_length,
        bass_panning,
        hihat_panning,
        snare_panning,
        controller_count
    };

    static constexpr std::size_t max_voices = 8;

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    /// The rate at which drums are made. Other rates take their samples from between these.
    static constexpr std::uint32_t drum_rate = 44100;

    enum class Drum : std::uint8_t { bass, hihat, snare };

    /// The bass drum is a resonator without damping, in whole numbers as SunVox has it: `low` is
    /// its output, and its frequency is in 1/32768.
    struct Bass {
        std::int64_t low = 0;
        std::int64_t band = 0;
        std::int64_t start = 0; ///< Frequency of the first frame.
        std::int64_t body = 0;  ///< Frequency after the click.
        std::int64_t sweep = 0; ///< Part of it that falls to zero over `decay` frames.
        std::int64_t fall = 0;  ///< Part that does so over `short_length` frames.
        std::int64_t tone = 0;  ///< What the tone adds to the frequency.
        std::int32_t click = 0; ///< Frames of the click.
        std::int32_t decay = 0;
        std::int32_t length = 0; ///< Frames after the click.
        std::int32_t short_length = 0;
        std::int32_t power = 0;
        std::int32_t scale = 64; ///< The length controller.
    };

    /// Noise through a filter, for hi-hats and snare drums.
    struct Noise {
        Random random{};
        float previous = 0.0F; ///< For the differences of a hi-hat.
        float difference = 0.0F;
        float low = 0.0F;
        float band = 0.0F;
        float frequency = 0.0F;
        float damping = 0.0F;
        std::int32_t scale = 64; ///< The length controller.
        std::int32_t divisor = 1;
    };

    struct Voice {
        NoteId note = 0;
        bool playing = false;
        bool fresh = false; ///< Not rendered yet, so its gain needs no ramp.
        Drum drum = Drum::bass;
        std::uint8_t kit = 0;
        std::uint8_t variant = 0; ///< Which of the drums of its kind.
        std::int32_t velocity = 0;
        std::int32_t own_panning = pan_center;
        float amplitude = 0.0F;
        std::int32_t made = 0;         ///< Frames at drum_rate.
        std::int32_t total = 0;        ///< How many there are.
        std::array<float, 4> around{}; ///< The latest of them.
        std::uint32_t position = 0;    ///< Between the middle two, with 16 fractional bits.
        Bass bass;
        Noise noise;
        std::array<SmoothValue, max_channels> gain{}; ///< 256 is unity.
    };

    void handle(const Event& event) noexcept;
    void note_on(const Event& event) noexcept;
    void start_bass(Voice& voice) const noexcept;
    void start_noise(Voice& voice) const noexcept;
    void update_gain(Voice& voice) const noexcept;
    [[nodiscard]] static float make_frame(Voice& voice) noexcept;
    [[nodiscard]] static float bass_frame(Voice& voice) noexcept;
    [[nodiscard]] static float noise_frame(Voice& voice) noexcept;
    void render(Voice& voice, const Segment& segment) const noexcept;

    PrepareInfo info_;
    VoicePool<Voice, max_voices> voices_;
};

} // namespace tracker::modules
