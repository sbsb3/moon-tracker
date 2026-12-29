#pragma once

#include "modules/basic_module.h"

namespace tracker::modules {

/// Changes a controller of each module that it is linked to.
class MultiCtl final : public BasicModule<MultiCtl, 6> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "multictl",
        .name = "MultiCtl",
        .sunvox_type = "MultiCtl",
        .version = 1,
        .category = Category::misc,
        .sends_events = true,
        .sends_values = true,
    };

    enum Controller : std::uint8_t {
        value,
        gain,
        quantization,
        out_offset,
        response,
        rate,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    static constexpr std::size_t max_targets = 16;
    static constexpr std::size_t curve_points = 257;

    MultiCtl();
    void load_data(std::span<const DataBlock> blocks, std::vector<std::string>& issues) override;
    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    struct Target {
        std::uint32_t port = 0;
        std::int32_t min = 0;
        std::int32_t max = automation_max;
        std::uint8_t controller = 0; ///< 0 is none.
        std::int32_t last_sent = -1;
    };

    void reset() noexcept;
    void change(const Event& event, EventOutput& output) noexcept;
    void step(std::uint32_t offset, EventOutput& output) noexcept;
    /// Sends what changed, or everything.
    void send(bool all, std::uint32_t offset, EventOutput& output) noexcept;
    /// What becomes of the current value, from 0 to automation_max.
    [[nodiscard]] std::int32_t output_level() const noexcept;

    std::array<Target, max_targets> targets_;
    std::array<std::int32_t, curve_points> curve_{};
    std::uint32_t sample_rate_ = 44100;
    StepClock clock_;
    double current_ = 0.0;  ///< Follows the value.
    bool send_all_ = false; ///< At the next step.
};

} // namespace tracker::modules
