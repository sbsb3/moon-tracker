#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

namespace tracker::modules {

/// Changes the sound of its first input by the sound of the others.
class Modulator final : public BasicModule<Modulator, 5> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "modulator",
        .name = "Modulator",
        .sunvox_type = "Modulator",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
        .separate_inputs = true,
    };

    enum Controller : std::uint8_t {
        volume,
        type,
        mono,
        max_delay,
        interpolation,
        controller_count
    };

    enum Type : std::uint8_t {
        amplitude,
        phase,
        phase_absolute,
        add,
        subtract,
        minimum,
        maximum,
        bit_and,
        bit_xor,
        quieter,
        louder,
    };

    enum Interpolation : std::uint8_t { none, linear, spline };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    void handle(const Event& event) noexcept;
    /// `sources` are the links that are there: the carrier, then the modulators.
    void render(const Segment& segment, std::span<const InputLink> sources) noexcept;
    /// The longest delay of a setting, in frames.
    [[nodiscard]] std::uint32_t length(std::int32_t setting) const noexcept;
    /// What the delay line held `delay` frames ago.
    [[nodiscard]] float read(const float* channel, double delay) const noexcept;

    PrepareInfo info_;
    StereoBuffer buffer_;
    std::uint32_t position_ = 0;
    SmoothValue volume_;
};

} // namespace tracker::modules
