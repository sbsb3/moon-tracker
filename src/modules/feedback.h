#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

namespace tracker::modules {

/// One half of a pair that lets sound go in a circle. The engine delays what goes from one to the
/// other; see core::delays_sound(). The module itself only has a volume.
class Feedback final : public BasicModule<Feedback, 2> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "feedback",
        .name = "Feedback",
        .sunvox_type = "Feedback",
        .version = 1,
        .category = Category::misc,
        .audio_inputs = 2,
        .audio_outputs = 2,
    };

    enum Controller : std::uint8_t { volume, mono, controller_count };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    PrepareInfo info_;
    SmoothValue volume_;
};

} // namespace tracker::modules
