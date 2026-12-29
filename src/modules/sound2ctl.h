#pragma once

#include "modules/basic_module.h"

namespace tracker::modules {

/// Turns the level of its input into changes of a controller.
class Sound2Ctl final : public BasicModule<Sound2Ctl, 11> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "sound2ctl",
        .name = "Sound2Ctl",
        .sunvox_type = "Sound2Ctl",
        .version = 1,
        .category = Category::misc,
        .audio_inputs = 2,
        .sends_events = true,
        .sends_values = true,
    };

    enum Controller : std::uint8_t {
        rate,
        channels,
        absolute,
        gain,
        smooth,
        mode,
        out_min,
        out_max,
        out_controller,
        record,
        only_changes,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    void reset() noexcept;
    void listen(const Segment& segment, std::uint32_t first, std::uint32_t frames) noexcept;
    void send(EventOutput& output, std::uint32_t offset) noexcept;

    std::uint32_t sample_rate_ = 44100;
    StepClock clock_;
    float sum_ = 0.0F; ///< Of the frames since the last step.
    std::uint32_t frames_ = 0;
    float level_ = 0.0F;
    std::int32_t last_sent_ = -1;
};

} // namespace tracker::modules
