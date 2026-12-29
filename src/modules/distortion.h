#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"
#include "modules/random.h"

namespace tracker::modules {

/// Bends the sound with one of several curves, with fewer bits, a lower sample rate and noise if
/// wanted.
class Distortion final : public BasicModule<Distortion, 6> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "distortion",
        .name = "Distortion",
        .sunvox_type = "Distortion",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
    };

    enum Controller : std::uint8_t {
        volume,
        type,
        power,
        bit_depth,
        frequency,
        noise,
        controller_count
    };
    /// All from triangle_fold on are newer than SunVox 1.3b.
    enum Type : std::uint8_t {
        clip,
        fold,
        triangle_fold,     ///< Folds as often as needed, but never across zero.
        signed_fold,       ///< Folds as often as needed.
        fold_and_overflow, ///< Folds the negative half and lets the rest overflow.
        overflow,          ///< Like a 16 bit number that is too large.
        cubic,
        sine,
        fourth_power,
        root,
        ratio
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    void handle(const Event& event) noexcept;
    void render(const Segment& segment) noexcept;

    PrepareInfo info_;
    std::uint32_t hold_time_ = 0;            ///< Rises by the frequency, up to the sample rate.
    std::array<float, max_channels> held_{}; ///< Repeated to lower the sample rate.
    bool holding_ = false;                   ///< False until the first sample is held.
    SmoothValue gain_;
    Random random_;
};

} // namespace tracker::modules
