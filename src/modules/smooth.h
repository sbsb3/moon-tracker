#pragma once

#include "modules/basic_module.h"

namespace tracker::modules {

/// Follows the wave of its input, but no faster than its settings allow.
class Smooth final : public BasicModule<Smooth, 6> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "smooth",
        .name = "Smooth",
        .sunvox_type = "Smooth",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
    };

    enum Controller : std::uint8_t {
        rise,
        fall,
        fall_is_rise,
        scale,
        mode,
        mono,
        controller_count
    };
    enum Mode : std::uint8_t { linear, low_pass };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    void update() noexcept;

    double sample_rate_ = 44100.0;
    double up_ = 0.0; ///< The largest step of a frame, or the filter's share of the difference.
    double down_ = 0.0;
    std::array<double, max_channels> levels_{};
};

} // namespace tracker::modules
