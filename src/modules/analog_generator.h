#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"
#include "modules/random.h"

#include <array>
#include <cstdint>

namespace tracker::modules {

/// A subtractive synth: two oscillators and noise, a filter with its own envelope, and a volume
/// envelope.
class AnalogGenerator final : public BasicModule<AnalogGenerator, 38> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "analog_generator",
        .name = "Analog Generator",
        .sunvox_type = "Analog generator",
        .version = 1,
        .category = Category::synth,
        .audio_inputs = 0,
        .audio_outputs = 2,
        .accepts_notes = true,
    };

    enum Controller : std::uint8_t {
        volume,
        waveform,
        panning,
        attack,
        release,
        sustain,
        exponential_envelope,
        duty_cycle,
        osc2,
        filter,
        filter_frequency,
        filter_resonance,
        filter_exponential,
        filter_attack,
        filter_release,
        filter_envelope,
        polyphony,
        mode,
        noise,
        osc2_volume,
        osc2_mode,
        osc2_phase,
        // Options.
        envelope_key_scaling,
        filter_envelope_key_scaling,
        volume_key_scaling,
        frequency_key_scaling,
        frequency_velocity,
        half_frequency,
        smooth_frequency,
        reverse_key_scaling,
        retain_phase,
        random_phase,
        note_frequency,
        resonance_velocity,
        true_zero,
        always_osc2,
        /// SunVox's "increased accuracy". It changes nothing: frequencies are always exact here.
        accurate_frequency,
        old_voices, ///< Released voices aren't taken first. Only in songs begun before 2.1.3.1.
        controller_count
    };

    enum Waveform : std::uint8_t {
        triangle,
        saw,
        square,
        sampled_noise,
        drawn,
        sine,
        half_sine,
        absolute_sine,
        drawn_spline,
        noise_spline,
        white,
        pink,
        red,
        blue,
        violet,
        grey,
        harmonics,
    };

    static constexpr std::size_t max_voices = 32;
    static constexpr std::size_t drawn_size = 32;
    static constexpr std::uint8_t old_block = 2; ///< Data block with the option for old songs.
    static constexpr std::array<std::int8_t, drawn_size> default_drawing{modules::default_drawing};

    static const std::array<ControllerInfo, controller_count> controller_info;

    AnalogGenerator() noexcept;

    void load_data(std::span<const DataBlock> blocks, std::vector<std::string>& issues) override;
    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    static constexpr std::size_t table_size = 1024;
    static constexpr std::int32_t follow = -1; ///< The voice has no value of its own.

    enum class Stage : std::uint8_t { attack, hold, release, done };

    struct Envelope {
        Stage stage = Stage::done;
        double level = 0.0; ///< 0 to 1.
    };

    struct FilterState {
        float low = 0.0F;
        float high = 0.0F;
        float band = 0.0F;
    };

    struct NoiseState {
        Random random{};
        std::array<float, 3> memory{};
    };

    struct Voice {
        NoteId note = 0;
        bool playing = false;
        bool held = false;
        bool fresh = false; ///< Not rendered yet, so its gain needs no ramp.
        std::int32_t velocity = 0;
        std::int32_t pitch = 0;
        // What the voice sets for itself.
        std::int32_t own_volume = 256;
        std::int32_t own_panning = pan_center;
        std::int32_t own_waveform = follow;
        std::int32_t own_duty = follow;
        std::int32_t own_filter = follow;
        std::int32_t own_frequency = follow;
        std::int32_t own_resonance = follow;
        std::uint64_t phase = 0; ///< 32 fractional bits, in cycles of the note.
        std::uint64_t phase2 = 0;
        double step = 0.0; ///< Phase per frame.
        double target_step = 0.0;
        double step_change = 0.0;
        std::uint32_t glide = 0; ///< Frames until the target.
        Envelope envelope;
        Envelope filter_envelope;
        std::uint32_t age = 0; ///< Frames rendered, for the steps of the filter.
        float cutoff = 0.0F;
        float damping = 1.5F;
        std::array<FilterState, 2> filter{};
        std::array<NoiseState, 2> colour{};
        Random random{};
        std::array<SmoothValue, max_channels> gain{}; ///< 65536 is unity.
    };

    void handle(const Event& event, const Timing& timing) noexcept;
    void handle_voice(const Event& event) noexcept;
    void note_on(const Event& event) noexcept;
    void release_voice(Voice& voice) const noexcept;
    void update_gain(Voice& voice) const noexcept;
    void update_filter(Voice& voice) const noexcept;
    [[nodiscard]] double step_for(std::int32_t pitch) const noexcept;
    [[nodiscard]] double envelope_speed(std::int32_t setting, std::int32_t pitch,
                                        bool scaled) const noexcept;
    void advance(Envelope& envelope, double attack_speed, double release_speed,
                 bool sustained) const noexcept;
    [[nodiscard]] float oscillator(std::int32_t wave, std::uint64_t phase, double step, float duty,
                                   NoiseState& colour) const noexcept;
    void render(Voice& voice, const Segment& segment) noexcept;

    PrepareInfo info_;
    VoicePool<Voice, max_voices> voices_;
    std::array<std::int8_t, drawn_size> drawn_{};
    /// For the harmonics waveform: table n holds the first n + 1 harmonics.
    std::vector<std::array<float, table_size>> tables_;
    std::uint64_t notes_ = 0; ///< Played since prepare(), to seed each voice's noise.
};

} // namespace tracker::modules
