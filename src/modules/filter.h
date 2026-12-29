#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"
#include "modules/filter_lfo.h"

namespace tracker::modules {

/// A resonant filter whose settings move gradually to new values, with an LFO on its frequency.
class Filter final : public BasicModule<Filter, 15> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "filter",
        .name = "Filter",
        .sunvox_type = "Filter",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
    };

    enum Controller : std::uint8_t {
        volume,
        frequency,
        resonance,
        type,
        response,
        mode,
        impulse,
        mix,
        lfo_frequency,
        lfo_amplitude,
        set_lfo_phase,
        exponential,
        rolloff,
        lfo_frequency_unit,
        lfo_waveform,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    static constexpr std::size_t max_stages = 4;

    struct State {
        float band = 0.0F;
        float low = 0.0F;
        float last = 0.0F; ///< The previous output of the high-pass and notch types.
    };

    /// Multipliers in 1/1024.
    struct Coefficients {
        float frequency = 0.0F;
        float damping = 0.0F;
    };

    void handle(const Event& event) noexcept;
    void render(const Segment& segment, const Timing& timing) noexcept;
    void clear() noexcept;
    void apply_impulse() noexcept;
    /// Counts a frame. True if a tick is due.
    [[nodiscard]] bool advance_clock() noexcept;
    /// The frequency that the controllers and the LFO call for.
    [[nodiscard]] std::int32_t target_frequency() const noexcept;
    /// Moves the LFO, and the settings towards their targets. Happens every 5 ms, or every
    /// millisecond if the LFO's frequency is in ms or Hz.
    void tick(const Timing& timing) noexcept;
    void update_gains(std::uint32_t ramp_frames) noexcept;
    [[nodiscard]] Coefficients coefficients() const noexcept;
    [[nodiscard]] float filter(State& state, float input, Coefficients by) const noexcept;

    PrepareInfo info_;
    std::array<std::array<State, max_stages>, max_channels> states_{};
    std::uint32_t tick_position_ = 0; ///< For the LFO's own unit, whose ticks last whole frames.
    StepClock fine_clock_;            ///< For the others.
    FilterLfo lfo_;
    // Current settings, in 1/256 of a controller unit.
    std::int32_t moving_volume_ = 0;
    std::int32_t moving_frequency_ = 0;
    std::int32_t moving_resonance_ = 0;
    SmoothValue dry_gain_;
    SmoothValue wet_gain_;
};

} // namespace tracker::modules
