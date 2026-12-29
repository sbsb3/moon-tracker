#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

namespace tracker::modules {

/// Five band-pass filters that sound like a vowel.
class VocalFilter final : public BasicModule<VocalFilter, 14> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "vocal_filter",
        .name = "Vocal filter",
        .sunvox_type = "Vocal filter",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
    };

    enum Controller : std::uint8_t {
        volume,
        bandwidth,
        amplitude_add,
        formants,
        vowel,
        character,
        mono,
        random_frequency,
        random_seed,
        vowel_1, ///< The vowels that the setting "vowel" goes through.
        vowel_2,
        vowel_3,
        vowel_4,
        vowel_5,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    /// The last two inputs and outputs.
    struct State {
        float x1 = 0.0F;
        float x2 = 0.0F;
        float y1 = 0.0F;
        float y2 = 0.0F;
    };

    struct Formant {
        float b0 = 0.0F;
        float b2 = 0.0F;
        float a1 = 0.0F;
        float a2 = 0.0F;
        SmoothValue gain;
        std::array<State, max_channels> states{};
    };

    void handle(const Event& event) noexcept;
    void render(const Segment& segment) noexcept;
    void update_formants(std::uint32_t ramp_frames) noexcept;

    PrepareInfo info_;
    std::array<Formant, 5> formants_{};
};

} // namespace tracker::modules
