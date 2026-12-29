#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

namespace tracker::modules {

/// A short delay whose length swings up and down, which bends the pitch.
class Vibrato final : public BasicModule<Vibrato, 7> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "vibrato",
        .name = "Vibrato",
        .sunvox_type = "Vibrato",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
        .accepts_notes = true, // They restart the cycle.
    };

    enum Controller : std::uint8_t {
        volume,
        amplitude,
        frequency,
        mono,
        set_phase,
        frequency_unit,
        exponential,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    void handle(const Event& event) noexcept;
    void render(const Segment& segment, const Timing& timing) noexcept;
    void update(std::uint32_t ramp_frames) noexcept;
    void restart_cycle() noexcept;
    /// The length of one cycle in frames.
    [[nodiscard]] double period(const Timing& timing) const noexcept;

    PrepareInfo info_;
    StereoBuffer buffer_;
    std::uint32_t position_ = 0;
    std::uint32_t phase_ = 0; ///< A whole cycle is the range of the type.
    SmoothValue volume_;
    SmoothValue depth_; ///< Half of the longest delay, in 1/256 frames.
};

} // namespace tracker::modules
