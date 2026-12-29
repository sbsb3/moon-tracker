#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

namespace tracker::modules {

/// Turns loud parts down. Another of its inputs can say what is loud.
class Compressor final : public BasicModule<Compressor, 7> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "compressor",
        .name = "Compressor",
        .sunvox_type = "Compressor",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
        .separate_inputs = true,
    };

    enum Controller : std::uint8_t {
        volume,
        threshold,
        slope,
        attack,
        release,
        mode,
        side_chain,
        controller_count
    };

    enum Mode : std::uint8_t { peak, rms, peak_without_delay };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    void handle(const Event& event) noexcept;
    void render(const Segment& segment, const InputLink* side) noexcept;
    void restart() noexcept;
    /// The gain that a level calls for.
    [[nodiscard]] float gain_for(float level) const noexcept;
    /// Moves the gain towards a new one, at the speed of the attack or the release.
    void follow(float target) noexcept;
    void update_times() noexcept;

    PrepareInfo info_;
    StereoBuffer delay_; ///< One window long.
    std::uint32_t position_ = 0;
    float peak_ = 0.0F;
    float squares_ = 0.0F; ///< Of both channels, whose RMS is taken together.
    float from_ = 1.0F;    ///< The gain over a window moves from this
    float to_ = 1.0F;      ///< to this.
    float gain_ = 1.0F;    ///< Follows them.
    float attack_keep_ = 0.0F;
    float release_keep_ = 0.0F;
    SmoothValue volume_;
};

} // namespace tracker::modules
