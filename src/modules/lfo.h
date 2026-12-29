// Written from the output of SunVox 2.1.4d; see docs/effect-modules.md.

#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"
#include "modules/random.h"

#include <cstdint>

namespace tracker::modules {

/// Slow changes of volume or panning, or the wave that would cause them.
class Lfo final : public BasicModule<Lfo, 16> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "lfo",
        .name = "LFO",
        .sunvox_type = "LFO",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
        .accepts_notes = true,
    };

    enum Controller : std::uint8_t {
        volume,
        type,
        power,
        frequency,
        shape,
        set_phase,
        mono,
        frequency_unit,
        duty_cycle,
        generator,
        frequency_scale,
        smooth,
        sine_quality,
        transpose,
        finetune,
        old_range,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    enum Shape : std::uint8_t {
        half_sine_wave,
        square,
        sine,
        saw,
        falling_saw,
        random,
        triangle,
        smooth_random
    };

    void handle(const Event& event) noexcept;
    /// False if it is turned off.
    bool render(const Segment& segment, const Timing& timing) noexcept;
    void restart() noexcept;
    /// How far the phase moves in a frame.
    [[nodiscard]] std::uint64_t step_size(const Timing& timing) const noexcept;
    /// The wave at a phase, from 0 to 1.
    [[nodiscard]] double wave(std::uint64_t phase) const noexcept;
    [[nodiscard]] double sine_wave(std::uint64_t phase) const noexcept;
    [[nodiscard]] double draw() noexcept;

    PrepareInfo info_;
    std::uint64_t phase_ = 0; ///< A whole cycle is 2^64.
    double drawn_ = 0.0;      ///< The random number of this cycle.
    double drawn_before_ = 0.0;
    Random random_;
    SmoothValue gain_;
    SmoothValue depth_;
};

} // namespace tracker::modules
