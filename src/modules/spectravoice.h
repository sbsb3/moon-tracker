#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace tracker::modules {

/// Plays a looped sound made from a spectrum of up to 16 harmonics. The sound is computed in
/// prepare(), so changes of the harmonics or the resolution are heard only after the next one.
class SpectraVoice final : public BasicModule<SpectraVoice, 16> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "spectravoice",
        .name = "SpectraVoice",
        .sunvox_type = "SpectraVoice",
        .version = 1,
        .category = Category::synth,
        .audio_inputs = 0,
        .audio_outputs = 2,
        .accepts_notes = true,
    };

    enum Controller : std::uint8_t {
        volume,
        panning,
        attack,
        release,
        polyphony,
        mode,
        sustain,
        resolution,
        harmonic, ///< Which one the next four controllers show and change.
        harmonic_frequency,
        harmonic_volume,
        harmonic_width,
        harmonic_type,
        // What SunVox does in old songs. Its files don't say so: the importer sets these.
        old_times,  ///< Rounds the envelope's times, so that the shortest take no time.
        old_voices, ///< Without a free voice, takes the next one even if another is released.
        as_archive, ///< 1024 envelope levels, and a wave that can have a constant part.
        controller_count
    };

    enum Mode : std::uint8_t { linear, linear_mono, nearest, nearest_mono, cubic };

    enum Shape : std::uint8_t {
        half_sine_shape,
        square_shape,
        organ1, ///< The organs repeat the harmonic at 8 multiples of its frequency.
        organ2,
        organ3,
        organ4,
        sine_shape,
        random_shape, ///< Up to nine narrow peaks. The width chooses which.
        triangle1,
        triangle2,  ///< With curved sides.
        overtones1, ///< These repeat triangle2 at up to 16 multiples, each quieter than the last.
        overtones2,
        overtones3,
        overtones4,
        wide_overtones1, ///< The same, but each is also wider than the last.
        wide_overtones2,
        wide_overtones3,
        wide_overtones4,
        metal_shape, ///< Lines all over the spectrum. The width chooses which.
        shape_count
    };

    static constexpr std::size_t max_voices = 32;
    static constexpr std::size_t max_harmonics = 16;
    static constexpr std::uint8_t old_block = 4; ///< Data block with the options for old songs.
    static constexpr std::int32_t top_frequency = 22050;

    struct Harmonic {
        std::int32_t frequency = 0; ///< Hz, when 44100 steps of the wave are played per second.
        std::int32_t volume = 0;    ///< Up to 255, like the width.
        std::int32_t width = 0;
        std::int32_t shape = 0; ///< One of Shape.

        bool operator==(const Harmonic&) const = default;
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    /// The loudest part of the harmonics, up to 255, at each frequency of a wave with `size` steps,
    /// a power of two. Number n stands for n * 44100 / size Hz. For the interface.
    [[nodiscard]] static std::vector<std::int32_t> spectrum(std::span<const Harmonic> harmonics,
                                                            std::uint32_t size);

    void load_data(std::span<const DataBlock> blocks, std::vector<std::string>& issues) override;
    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    struct Voice {
        NoteId note = 0;
        bool playing = false;
        bool held = false;
        bool fresh = false; ///< Not rendered yet, so its gain needs no ramp.
        std::int32_t velocity = 0;
        std::int32_t panning = 0;
        std::uint64_t phase = 0; ///< 16 fractional bits.
        std::uint64_t step = 0;
        std::uint32_t envelope = 0;                   ///< Up to envelope_max.
        std::array<SmoothValue, max_channels> gain{}; ///< 256 is unity.
    };

    /// One period of the sound.
    [[nodiscard]] std::vector<std::int16_t> synthesize(std::uint32_t size) const;

    void handle(const Event& event) noexcept;
    void set_harmonic(std::size_t controller) noexcept;
    void note_on(const Event& event) noexcept;
    void update_gain(Voice& voice) const noexcept;
    /// Renders and adds one voice. False if it made no sound.
    bool render(Voice& voice, const Segment& segment, unsigned channels) noexcept;
    template <typename Read>
    void render(Voice& voice, const Segment& segment, unsigned channels, Read read) noexcept;

    PrepareInfo info_;
    VoicePool<Voice, max_voices> voices_;
    std::array<Harmonic, max_harmonics> harmonics_{{{1098, 255, 3, half_sine_shape}}};
    std::vector<std::int16_t> wave_; ///< The size is a power of two.
    std::uint32_t start_ = 0;        ///< Where the next note begins, so that chords sound wider.
};

} // namespace tracker::modules
