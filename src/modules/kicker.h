#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

namespace tracker::modules {

/// Bass drum: a tone whose pitch falls with its envelope.
class Kicker final : public BasicModule<Kicker, 12> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "kicker",
        .name = "Kicker",
        .sunvox_type = "Kicker",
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
        volume_boost,
        acceleration,
        polyphony,
        anticlick,
        old_times,  ///< Envelope times are rounded down in steps of 1024 frames.
        weak_boost, ///< Boost has a 64th of its effect.
        old_levels, ///< The envelope has 1024 levels, and boost ignores it. Only in 1.3b's songs.
        controller_count
    };

    enum Waveform : std::uint8_t { triangle, square, sine };

    static constexpr std::size_t max_voices = 4;
    static constexpr std::uint8_t old_block = 0; ///< Data block with the options for old songs.

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    struct Voice {
        NoteId note = 0;
        bool playing = false;
        bool held = false;         ///< Attacking. There is no sustain, so it ends by itself.
        bool falling_fast = false; ///< Until the envelope reaches the slower part.
        bool fresh = false;        ///< Not rendered yet, so its gain needs no ramp.
        std::int32_t velocity = 0;
        std::int32_t waveform = 0;
        std::uint64_t phase = 0; ///< 16 fractional bits.
        std::uint64_t step = 0;
        std::uint32_t envelope = 0;                   ///< Up to envelope_max.
        std::array<SmoothValue, max_channels> gain{}; ///< 65536 is unity.
    };

    void handle(const Event& event) noexcept;
    void update_gain(Voice& voice) const noexcept;
    void render(Voice& voice, const Segment& segment) const noexcept;
    template <typename Wave>
    void render(Voice& voice, const Segment& segment, Wave wave) const noexcept;

    PrepareInfo info_;
    VoicePool<Voice, max_voices> voices_;
};

} // namespace tracker::modules
