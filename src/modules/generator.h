#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

#include <array>
#include <span>
#include <string>
#include <vector>

namespace tracker::modules {

/// Basic waveforms with a volume envelope. The input can modulate the frequency.
class Generator final : public BasicModule<Generator, 14> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "generator",
        .name = "Generator",
        .sunvox_type = "Generator",
        .version = 1,
        .category = Category::synth,
        .audio_inputs = 1,
        .audio_outputs = 2,
        .accepts_notes = true,
    };

    enum Controller : std::uint8_t {
        volume,
        waveform,
        panning,
        attack,
        release,
        polyphony,
        mode,
        sustain,
        modulation,
        duty_cycle,
        // What SunVox does in old songs. Its files don't say so: the importer sets these.
        old_times,     ///< Rounds the envelope's times, so that the shortest take no time.
        old_square,    ///< Modulation applies the volume twice to a square wave.
        old_voices,    ///< Without a free voice, takes the next one even if another is released.
        coarse_levels, ///< The envelope has 1024 levels. Only in songs of 1.3b.
        controller_count
    };

    enum Waveform : std::uint8_t {
        triangle,
        saw,
        square,
        noise,
        drawn,
        sine,
        half_sine,
        absolute_sine,
        pulse_sine
    };

    static constexpr std::size_t max_voices = 16;
    static constexpr std::size_t drawn_size = 32; ///< Signed bytes in data block 0.
    static constexpr std::uint8_t old_block = 1;  ///< Data block with the options for old songs.
    static constexpr std::array<std::int8_t, drawn_size> default_drawing{modules::default_drawing};

    static const std::array<ControllerInfo, controller_count> controller_info;

    void load_data(std::span<const DataBlock> blocks, std::vector<std::string>& issues) override;
    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    struct Voice {
        NoteId note = 0;
        bool playing = false;
        bool held = false;  ///< Attack or sustain, as opposed to release.
        bool fresh = false; ///< Not rendered yet, so its gain needs no ramp.
        std::int32_t velocity = 0;
        std::int32_t waveform = 0;
        std::int32_t panning = 0;
        std::uint64_t phase = 0; ///< 16 fractional bits.
        std::uint64_t step = 0;
        std::uint32_t envelope = 0;                   ///< Up to envelope_max.
        std::array<SmoothValue, max_channels> gain{}; ///< 256 is unity.
    };

    struct Settings;

    void handle(const Event& event) noexcept;
    void note_on(const Event& event) noexcept;
    void update_gain(Voice& voice) const noexcept;
    /// Renders and adds one voice. False if it made no sound.
    bool render(Voice& voice, const Segment& segment, const Settings& settings) noexcept;
    template <typename Wave>
    void render(Voice& voice, const Segment& segment, const Settings& settings, Wave wave) noexcept;

    PrepareInfo info_;
    std::array<std::int8_t, drawn_size> drawing_ = default_drawing;
    VoicePool<Voice, max_voices> voices_;
};

} // namespace tracker::modules
