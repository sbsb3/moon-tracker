#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

namespace tracker::modules {

/// Two sine oscillators, of which one modulates the phase of the other.
class Fm final : public BasicModule<Fm, 19> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "fm",
        .name = "FM",
        .sunvox_type = "FM",
        .version = 1,
        .category = Category::synth,
        .audio_inputs = 0,
        .audio_outputs = 2,
        .accepts_notes = true,
    };

    enum Controller : std::uint8_t {
        carrier_volume,
        modulator_volume,
        panning,
        carrier_multiplier,
        modulator_multiplier,
        modulator_feedback,
        carrier_attack,
        carrier_decay,
        carrier_sustain,
        carrier_release,
        modulator_attack,
        modulator_decay,
        modulator_sustain,
        modulator_release,
        modulator_scaling,
        polyphony,
        mode,
        old_voices, ///< Released voices aren't taken first. Only in songs begun before 2.1.3.1.
        old_sine,   ///< The sine of 1.3b's table. Only in its songs.
        controller_count
    };

    static constexpr std::size_t max_voices = 16;
    static constexpr std::uint8_t old_block = 0; ///< Data block with the options for old songs.

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    /// The sound is made at this rate and converted to the output's.
    static constexpr std::uint32_t internal_rate = 44100;
    static constexpr std::uint32_t chunk = 256;
    /// A note that takes the voice of another fades in over so long, from the other's last frame.
    static constexpr std::uint32_t takeover_frames = 32;

    struct Voice {
        NoteId note = 0;
        bool playing = false;
        bool held = false;
        bool fresh = false; ///< Not rendered yet, so its gain needs no ramp.
        std::int32_t velocity = 0;
        std::int32_t key = 0;
        std::uint32_t step = 0;
        std::uint32_t carrier_phase = 0; ///< 22 bits make a cycle.
        std::uint32_t modulator_phase = 0;
        std::uint32_t carrier_time = 0; ///< Position in the envelope.
        std::uint32_t modulator_time = 0;
        std::array<SmoothValue, max_channels> gain{}; ///< Unity is 65536, or 256 as in 1.3b.
        std::array<float, max_channels> last{};       ///< The frame before.
        std::array<float, max_channels> leftover{};   ///< Of the note that had the voice before.
        std::uint32_t fade = 0;                       ///< Frames until that is gone.
    };

    /// Attack, decay and release in one table. Three times 512 steps, and room to interpolate.
    struct Envelope {
        std::array<std::int32_t, 1540> levels{}; ///< With 16 fractional bits.
        std::uint32_t sustain_end = 0;           ///< In table entries.
        std::uint32_t size = 0;

        void build(std::int32_t peak, std::int32_t sustain, std::int32_t attack, std::int32_t decay,
                   std::int32_t release) noexcept;
        [[nodiscard]] std::int32_t at(std::uint32_t time, bool interpolate) const noexcept;
        /// The same without rounding, as later versions do.
        [[nodiscard]] float exactly_at(std::uint32_t time, bool interpolate) const noexcept;
    };

    using Buffer = std::array<std::array<float, chunk>, max_channels>;

    void handle(const Event& event) noexcept;
    void update_gain(Voice& voice) const noexcept;
    void update_envelopes() noexcept;
    /// False if nothing sounds.
    bool render(const Segment& segment) noexcept;
    /// Converts the voices to the output's rate as later versions do. False if nothing sounds.
    bool convert(const Segment& segment, std::uint32_t begin, std::uint32_t frames) noexcept;
    /// True if neither a voice nor what is left of one sounds.
    [[nodiscard]] bool silent() noexcept;
    /// Fills the internal buffer. False if no voice plays.
    bool render_voices(std::uint32_t frames) noexcept;
    template <bool OldSine> void render(Voice& voice, std::uint32_t frames) noexcept;

    PrepareInfo info_;
    std::uint32_t smoothing_frames_ = 0; ///< At the internal rate.
    VoicePool<Voice, max_voices> voices_;
    Envelope carrier_envelope_;
    Envelope modulator_envelope_;
    bool envelopes_changed_ = true;
    Buffer buffer_{};

    // Conversion to the output's rate.
    std::uint32_t max_output_frames_ = chunk; ///< That one internal buffer is enough for.
    std::uint32_t position_ = 0;              ///< Between two frames, in units of 1/output rate.
    std::array<float, max_channels> previous_{};
    std::array<float, max_channels> next_{};

    // The same in later versions, which draw a cubic curve through four frames. The position is
    // between the second and the third of them, with 16 fractional bits.
    std::array<std::array<float, 4>, max_channels> around_{};
    bool waiting_ = true; ///< The next note begins in the second one.
};

} // namespace tracker::modules
