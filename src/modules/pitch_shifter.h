#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

namespace tracker::modules {

/// Changes the pitch of its input without changing its speed.
///
/// Two readers move through the recent sound faster or slower than it arrives, half a grain apart.
/// One fades out where it has to jump, while the other is in the middle of its way.
class PitchShifter final : public BasicModule<PitchShifter, 7> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "pitch_shifter",
        .name = "Pitch Shifter",
        .sunvox_type = "Pitch shifter",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
        .accepts_notes = true, // They set the pitch.
    };

    enum Controller : std::uint8_t {
        volume,
        pitch,
        pitch_scale,
        feedback,
        grain_size,
        mode,
        bypass,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    static constexpr std::uint32_t all_wet = 1U << 30U;

    void handle(const Event& event) noexcept;
    void render(const Segment& segment) noexcept;
    void update(std::uint32_t ramp_frames) noexcept;
    /// Frames from one reader to the other.
    [[nodiscard]] std::uint32_t half_grain() const noexcept;
    /// How far the pitch moves, in 1/64 semitones.
    [[nodiscard]] std::int32_t shift() const noexcept;

    PrepareInfo info_;
    StereoBuffer buffer_;
    std::uint32_t position_ = 0;
    std::uint32_t half_ = 1;
    std::int32_t pitch_ = 0;      ///< In tenths of a semitone, before the scale.
    std::int64_t way_ = 0;        ///< How far the readers are, below half_ in 1/32768 frames.
    std::int64_t step_ = 0;       ///< What is added to it with every frame.
    std::uint32_t wet_ = all_wet; ///< The rest is the unchanged input.
    SmoothValue volume_;
    SmoothValue feedback_;
};

} // namespace tracker::modules
