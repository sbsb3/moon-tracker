#pragma once

#include "modules/basic_module.h"
#include "modules/filter_lfo.h"

namespace tracker::modules {

/// A filter of up to eight identical biquads in a row, with an LFO on its frequency.
class FilterPro final : public BasicModule<FilterPro, 17> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "filterpro",
        .name = "Filter Pro",
        .sunvox_type = "Filter Pro",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
    };

    enum Controller : std::uint8_t {
        volume,
        type,
        frequency,
        finetune,
        frequency_scale,
        exponential,
        q,
        gain,
        rolloff,
        response,
        mode,
        mix,
        lfo_frequency,
        lfo_amplitude,
        lfo_waveform,
        set_lfo_phase,
        lfo_frequency_unit,
        controller_count
    };

    enum Type : std::uint8_t {
        low_pass,
        high_pass,
        band_pass,
        band_pass_peak,
        notch,
        all_pass,
        peaking,
        low_shelf,
        high_shelf,
        low_pass_6db,
        high_pass_6db
    };

    static constexpr std::size_t max_stages = 8;

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    /// Of one stage, in direct form I, with a0 taken as 1.
    struct Coefficients {
        double b0 = 0.0;
        double b1 = 0.0;
        double b2 = 0.0;
        double a1 = 0.0;
        double a2 = 0.0;
        bool operator==(const Coefficients&) const = default;
    };
    /// The last two inputs and outputs of a stage.
    struct Stage {
        double x1 = 0.0;
        double x2 = 0.0;
        double y1 = 0.0;
        double y2 = 0.0;
    };
    struct Cascade {
        Coefficients coefficients;
        std::array<std::array<Stage, max_stages>, max_channels> state{};
    };
    /// The controller values that move gradually, in their own units, except the frequency,
    /// which is what comes out of all the controllers that set it, in Hz.
    struct Glide {
        double volume = 0.0;
        double frequency = 0.0;
        double q = 0.0;
        double gain = 0.0;
        double mix = 0.0;
    };

    [[nodiscard]] std::size_t stages() const noexcept;
    [[nodiscard]] Glide target() const noexcept;
    [[nodiscard]] double cutoff() const noexcept;
    [[nodiscard]] Coefficients design(double hertz) const noexcept;
    void smooth() noexcept;
    void retune() noexcept;
    void clear() noexcept;
    void handle(const Event& event) noexcept;
    void render(const Segment& segment, const Timing& timing) noexcept;
    [[nodiscard]] double run(Cascade& cascade, std::size_t channel, double input,
                             std::size_t count) noexcept;

    PrepareInfo info_;
    Glide now_;
    Cascade current_;
    Cascade previous_;   ///< Fades out after a change, in the modes with smoothing.
    double hertz_ = 0.0; ///< The frequency of the current filter.
    std::uint32_t fade_position_ = 0;
    std::uint32_t fade_length_ = 0; ///< 0 if nothing fades.
    StepClock response_clock_;
    StepClock lfo_clock_;
    FilterLfo lfo_;
};

} // namespace tracker::modules
