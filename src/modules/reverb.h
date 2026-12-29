#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

namespace tracker::modules {

/// Eight comb filters side by side and four all-pass filters in a row for each channel.
class Reverb final : public BasicModule<Reverb, 10> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "reverb",
        .name = "Reverb",
        .sunvox_type = "Reverb",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
    };

    enum Controller : std::uint8_t {
        dry,
        wet,
        feedback,
        damp,
        width,
        freeze,
        mode,
        all_pass_mode,
        room_size,
        random_seed,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    struct DelayLine {
        std::vector<float> memory; ///< Enough for the largest room.
        std::size_t size = 1;      ///< The part in use.
        std::size_t touched = 1;   ///< The largest size since the memory was empty.
        std::size_t position = 0;
        float filtered = 0.0F; ///< The low-pass filter in a comb filter's feedback.

        void advance() noexcept {
            if (++position >= size) {
                position = 0;
            }
        }
    };

    /// Removes a constant offset, which the comb filters would amplify.
    struct DcBlocker {
        float input = 0.0F;
        float output = 0.0F;
    };

    struct Channel {
        std::array<DelayLine, 8> combs;
        std::array<DelayLine, 4> all_passes;
        DcBlocker blocker;
    };

    void handle(const Event& event) noexcept;
    void render(const Segment& segment) noexcept;
    void clear() noexcept;
    /// Gives the delay lines their sizes, which depend on the room and the seed.
    void resize() noexcept;
    void update(std::uint32_t ramp_frames) noexcept;
    /// The reverberation of one channel for one input sample.
    [[nodiscard]] float reverberate(Channel& channel, float input, std::size_t step) const noexcept;

    PrepareInfo info_;
    std::array<Channel, max_channels> channels_;
    bool used_ = false; ///< Whether there is anything to clear.
    float blocker_pole_ = 0.0F;
    float comb_feedback_ = 0.0F;
    float comb_input_ = 0.0F; ///< Share of new sound in the combs' low-pass filters.
    SmoothValue dry_gain_;
    SmoothValue wet_gain_;
    SmoothValue near_gain_; ///< Share of a channel's own sound, from 128 to 256.
};

} // namespace tracker::modules
