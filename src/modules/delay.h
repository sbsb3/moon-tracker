#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"
#include "modules/event_delay.h"

#include <cstdlib>
#include <memory>

namespace tracker::modules {

/// Repeats sound once per channel, or more often with feedback, up to a minute later. Does the same
/// with notes for the modules that it is linked to.
class Delay final : public BasicModule<Delay, 13> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "delay",
        .name = "Delay",
        .sunvox_type = "Delay",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
        .accepts_notes = true,
        .sends_events = true,
        .sends_notes = true,
    };

    enum Controller : std::uint8_t {
        dry,
        wet,
        delay_left,
        delay_right,
        volume_left,
        volume_right,
        mono,
        inverse,
        unit,
        multiplier,
        feedback,
        negative_feedback,
        all_pass,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    struct Free {
        void operator()(float* memory) const noexcept { std::free(memory); }
    };

    void handle(const Event& event) noexcept;
    void render(const Segment& segment, const Timing& timing) noexcept;
    void update_gains(std::uint32_t ramp_frames) noexcept;
    /// The delay for a setting, which is at least a frame.
    [[nodiscard]] std::uint32_t length(std::int32_t setting, const Timing& timing) const noexcept;
    /// What automation reaches with the current unit.
    [[nodiscard]] std::int32_t longest_setting() const noexcept;
    /// Uses more of the memory if a delay needs it. Sound from before the last turn is lost then.
    void make_room(std::uint32_t frames, const Timing& timing) noexcept;

    PrepareInfo info_;
    /// The left channel, then the right one, with `capacity_` frames each. It can be large, so it
    /// is never cleared: `filled_` tells what is valid. The system hands it out as it is used.
    std::unique_ptr<float[], Free> memory_;
    std::uint32_t capacity_ = 0;
    std::uint32_t size_ = 0; ///< The part of it that is used as a ring.
    std::uint32_t position_ = 0;
    std::uint32_t filled_ = 0; ///< How many of the latest frames are there.
    SmoothValue dry_gain_;
    std::array<SmoothValue, max_channels> wet_gain_;
    SmoothValue sign_; ///< -1 if inverted.
    SmoothValue back_; ///< The feedback with its sign.
    EventDelay events_;
};

} // namespace tracker::modules
