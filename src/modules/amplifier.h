#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

namespace tracker::modules {

/// Volume, balance, stereo width and simple changes of the wave.
class Amplifier final : public BasicModule<Amplifier, 9> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "amplifier",
        .name = "Amplifier",
        .sunvox_type = "Amplifier",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
    };

    enum Controller : std::uint8_t {
        volume,
        balance,
        dc_offset,
        inverse,
        width,
        absolute,
        fine_volume,
        gain,
        bipolar_offset,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    void update(std::uint32_t ramp_frames) noexcept;
    void render(const Segment& segment) noexcept;

    PrepareInfo info_;
    std::array<SmoothValue, controller_count> smooth_{}; ///< Not used for the switches.
};

} // namespace tracker::modules
