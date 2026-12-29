#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

namespace tracker::modules {

/// A three band equalizer.
class Eq final : public BasicModule<Eq, 4> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "eq",
        .name = "EQ",
        .sunvox_type = "EQ",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
    };

    enum Controller : std::uint8_t { low, middle, high, mono, controller_count };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    struct State {
        std::array<float, 4> lows{};    ///< Four low-pass filters in a row, at the low crossover.
        std::array<float, 4> uppers{};  ///< The same at the high one.
        std::array<float, 3> history{}; ///< The last inputs, newest first.
    };

    void render(const Segment& segment) noexcept;

    PrepareInfo info_;
    float low_step_ = 0.0F;
    float high_step_ = 0.0F;
    std::array<SmoothValue, 3> gains_{};
    std::array<State, max_channels> states_{};
};

} // namespace tracker::modules
