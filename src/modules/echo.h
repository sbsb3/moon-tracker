#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

namespace tracker::modules {

/// Repetitions that fade out, up to four seconds apart.
class Echo final : public BasicModule<Echo, 9> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "echo",
        .name = "Echo",
        .sunvox_type = "Echo",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
    };

    enum Controller : std::uint8_t {
        dry,
        wet,
        feedback,
        delay,
        stereo,
        unit,
        offset,
        filter,
        filter_frequency,
        controller_count
    };
    enum Filter : std::uint8_t { no_filter, low_pass, high_pass };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    void handle(const Event& event) noexcept;
    void render(const Segment& segment, const Timing& timing) noexcept;
    void update_gains(std::uint32_t ramp_frames) noexcept;

    PrepareInfo info_;
    StereoBuffer buffer_;
    std::uint32_t position_ = 0;
    SmoothValue dry_gain_;
    SmoothValue wet_gain_;
    float filter_step_ = 0.0F;
    std::array<float, max_channels> low_{}; ///< What the filter keeps of each channel.
};

} // namespace tracker::modules
