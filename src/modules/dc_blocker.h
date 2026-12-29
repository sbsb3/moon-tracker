#pragma once

#include "modules/basic_module.h"

namespace tracker::modules {

/// Removes a constant offset from the sound.
class DcBlocker final : public BasicModule<DcBlocker, 1> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "dc_blocker",
        .name = "DC Blocker",
        .sunvox_type = "DC Blocker",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
    };

    enum Controller : std::uint8_t { mono, controller_count };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    struct State {
        float input = 0.0F;
        float output = 0.0F;
    };

    float pole_ = 0.0F;
    std::array<State, max_channels> states_{};
};

} // namespace tracker::modules
