#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

namespace tracker::modules {

/// A short delay with feedback whose length keeps changing.
class Flanger final : public BasicModule<Flanger, 11> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "flanger",
        .name = "Flanger",
        .sunvox_type = "Flanger",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
        .accepts_notes = true,
    };

    enum Controller : std::uint8_t {
        dry,
        wet,
        feedback,
        delay,
        response,
        vibrato_speed,
        vibrato_power,
        vibrato_type,
        set_vibrato_phase,
        vibrato_unit,
        old_start,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    void handle(const Event& event) noexcept;
    void render(const Segment& segment, const Timing& timing) noexcept;
    void restart_vibrato() noexcept;
    /// Time between two steps of the vibrato, in 1/1000 of a frame.
    [[nodiscard]] std::uint32_t step_length() const noexcept;
    /// Moves on by a frame. True if a step of the vibrato is due then.
    [[nodiscard]] bool advance_clock() noexcept;
    void update_gains(std::uint32_t ramp_frames) noexcept;
    /// Where the delay is heading, in 1/1024 of the buffer.
    [[nodiscard]] std::int32_t target_delay() const noexcept;

    PrepareInfo info_;
    StereoBuffer buffer_;
    std::uint32_t position_ = 0;
    std::uint32_t step_position_ = 0; ///< Since the vibrato's last step, in 1/1000 of a frame.
    std::uint32_t vibrato_phase_ = 0; ///< A whole cycle is 2^32.
    std::int32_t moving_delay_ = 0;   ///< 1/1024 of the buffer, with 19 fractional bits.
    SmoothValue dry_gain_;
    SmoothValue wet_gain_;
};

} // namespace tracker::modules
