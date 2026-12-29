#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

namespace tracker::modules {

/// Changes the wave of its input by a drawn curve.
class WaveShaper final : public BasicModule<WaveShaper, 6> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "waveshaper",
        .name = "WaveShaper",
        .sunvox_type = "WaveShaper",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
    };

    enum Controller : std::uint8_t {
        input_volume,
        mix,
        output_volume,
        symmetric,
        mode,
        dc_filter,
        controller_count
    };

    /// Points of the curve.
    static constexpr std::size_t points = 256;

    static const std::array<ControllerInfo, controller_count> controller_info;

    WaveShaper() noexcept;

    void load_data(std::span<const DataBlock> blocks, std::vector<std::string>& issues) override;
    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    struct DcState {
        float input = 0.0F;
        float output = 0.0F;
    };

    void update(std::uint32_t ramp_frames) noexcept;
    void render(const Segment& segment) noexcept;
    [[nodiscard]] float shape(float input) const noexcept;

    PrepareInfo info_;
    std::array<std::uint16_t, points> curve_{};
    SmoothValue input_volume_;
    SmoothValue mix_;
    SmoothValue output_volume_;
    float pole_ = 0.0F;
    std::array<DcState, max_channels> dc_{};
};

} // namespace tracker::modules
