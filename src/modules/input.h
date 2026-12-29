#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

namespace tracker::modules {

/// Sound from outside the song, such as a microphone. Silent inside a MetaModule, as in SunVox.
class Input final : public BasicModule<Input, 2> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "input",
        .name = "Input",
        .sunvox_type = "Input",
        .version = 1,
        .category = Category::synth,
        .audio_outputs = 2,
    };

    enum Controller : std::uint8_t { volume, stereo, controller_count };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] std::vector<std::string> issues() const override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    PrepareInfo info_;
    SmoothValue volume_;
};

} // namespace tracker::modules
