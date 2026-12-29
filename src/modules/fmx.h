#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"
#include "modules/envelope.h"
#include "modules/random.h"

#include <array>
#include <cstdint>

namespace tracker::modules {

/// A synth with five operators that modulate each other: operator n can reach those after it, and
/// the output.
class Fmx final : public BasicModule<Fmx, 120> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "fmx",
        .name = "FMX",
        .sunvox_type = "FMX",
        .version = 1,
        .category = Category::synth,
        .audio_inputs = 2,
        .audio_outputs = 2,
        .accepts_notes = true,
    };

    static constexpr std::size_t operators = 5;

    enum Controller : std::uint8_t {
        volume,
        panning,
        rate,
        polyphony,
        channels,
        input_operator,
        input_wave,
        smooth,
        noise_filter,
        // One for each operator.
        op_volume,
        op_attack = op_volume + operators,
        op_decay = op_attack + operators,
        op_sustain_level = op_decay + operators,
        op_release = op_sustain_level + operators,
        op_attack_curve = op_release + operators,
        op_decay_curve = op_attack_curve + operators,
        op_release_curve = op_decay_curve + operators,
        op_sustain = op_release_curve + operators,
        op_pedal = op_sustain + operators,
        op_envelope_scaling = op_pedal + operators,
        op_volume_scaling = op_envelope_scaling + operators,
        op_velocity = op_volume_scaling + operators,
        op_wave = op_velocity + operators,
        op_noise = op_wave + operators,
        op_phase = op_noise + operators,
        op_multiplier = op_phase + operators,
        op_constant_pitch = op_multiplier + operators,
        op_self_modulation = op_constant_pitch + operators,
        op_feedback = op_self_modulation + operators,
        op_modulation = op_feedback + operators,
        op_output = op_modulation + operators, ///< Not for the last one.
        envelope_gain = op_output + operators - 1,
        old_voices, ///< Released voices aren't taken first. Only in songs begun before 2.1.3.1.
        controller_count
    };

    static constexpr std::size_t max_voices = 32;
    static constexpr std::uint8_t old_block = 1; ///< Data block with the option for old songs.
    static constexpr std::size_t wave_size = 256;
    /// Its first value again at the end.
    using Wave = std::array<float, wave_size + 1>;

    static const std::array<ControllerInfo, controller_count> controller_info;

    Fmx();

    void load_data(std::span<const DataBlock> blocks, std::vector<std::string>& issues) override;
    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    struct Operator {
        std::uint32_t phase = 0; ///< 2^24 is a cycle.
        float last = 0.0F;       ///< Its output before the envelope, for the feedback.
        float enveloped = 0.0F;  ///< And after it.
        Envelope envelope;
        SmoothVolume gain;
        std::array<float, 4> noise{}; ///< The latest points of the noise.
        float noise_place = 0.0F;     ///< Between the two in the middle.
        bool waits_for_pedal = false;
    };

    struct Voice {
        NoteId note = 0;
        bool playing = false;
        bool held = false;
        std::int32_t velocity = 0;
        std::int32_t key = 0;
        std::int32_t pitch = 0;
        std::int32_t panning = pan_center; ///< Added to that of the module.
        std::array<SmoothVolume, max_channels> sides{};
        std::array<Operator, operators> ops{};
        float last = 0.0F;          ///< Its latest sound.
        float fade_from = 0.0F;     ///< The sound of the note that this one replaced.
        std::int32_t fade_left = 0; ///< Its share, up to 32768.
        Random random{};            ///< Its own, so that the order of voices doesn't matter.
    };

    /// What the settings and a voice's note make of an operator.
    struct Settings {
        EnvelopeSettings envelope;
        const float* wave = nullptr;
        std::uint32_t step = 0;
        std::uint32_t phase = 0;
        std::int32_t gain = 0; ///< 32768 is unity.
        float noise = 0.0F;
        float noise_step = 1.0F; ///< Points per frame, at most 1.
        float self = 0.0F;
        float feedback = 0.0F;
        std::int32_t modulation = 0;
        std::uint32_t targets = 0; ///< See targets_of().
        bool stopped = false;
        bool takes_input = false;
    };

    void handle(const Event& event) noexcept;
    void note_on(const Event& event) noexcept;
    /// The gain of each channel, where 32768 is unity.
    [[nodiscard]] std::array<std::int32_t, max_channels>
    sides_of(const Voice& voice) const noexcept;
    void release_voice(Voice& voice) noexcept;
    /// Bit n is set if the sound of operator n can reach the output, perhaps through others.
    [[nodiscard]] std::uint32_t used_operators() const noexcept;
    [[nodiscard]] std::uint32_t targets_of(std::size_t op) const noexcept;
    [[nodiscard]] std::int32_t gain_of(const Voice& voice, std::size_t op) const noexcept;
    [[nodiscard]] EnvelopeSettings envelope_of(const Voice& voice, std::size_t op) const noexcept;
    [[nodiscard]] Settings settings_of(const Voice& voice, std::size_t op) const noexcept;
    [[nodiscard]] std::int32_t setting(std::size_t first, std::size_t op) const noexcept {
        return values_[first + op];
    }
    [[nodiscard]] float next_noise(Operator& state, Random& random, float step) noexcept;
    /// Follows a change of the sample rate setting.
    void update_rate() noexcept;
    /// Stores the input for the custom waveform. Returns for how many frames the waveform stays.
    [[nodiscard]] std::uint32_t capture(const float* input, std::uint32_t frames) noexcept;
    /// Makes the waveform of the input when there is enough of it.
    void use_captured() noexcept;
    [[nodiscard]] bool render(const Segment& segment) noexcept;
    /// Adds up the voices, at the module's own rate. False if none plays.
    [[nodiscard]] bool render_voices(const float* input, const std::array<float*, max_channels>& to,
                                     std::uint32_t frames) noexcept;
    void render_voice(Voice& voice, const float* input, const std::array<float*, max_channels>& to,
                      std::uint32_t frames) noexcept;

    PrepareInfo info_;
    VoicePool<Voice, max_voices> voices_;
    std::array<Wave, 10> waves_{};
    Random random_{};
    SmoothVolume volume_;
    float share_ = 0.0F;     ///< For volume_.
    float own_share_ = 0.0F; ///< For the gains of the operators.

    /// The rate that the voices play at. Below that of the output, a curve joins their frames.
    std::uint32_t rate_ = 44100;
    std::int32_t fade_step_ = 0; ///< What each frame takes from Voice::fade_left.
    std::uint32_t position_ = 0; ///< Between two frames of the voices, below the output's rate.
    std::array<std::array<float, 4>, max_channels> history_{}; ///< Their latest frames.
    static constexpr std::uint32_t chunk = 256;
    std::array<std::array<float, chunk + 1>, max_channels> buffer_{};
    std::array<float, chunk + 1> input_{};

    std::vector<float> captured_; ///< 20 ms of the input.
    std::size_t captured_count_ = 0;
    bool captured_used_ = false;
};

} // namespace tracker::modules
