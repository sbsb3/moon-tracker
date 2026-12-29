#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <memory>

namespace tracker::modules {

/// Records a piece of its input and repeats it.
class Loop final : public BasicModule<Loop, 9> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "loop",
        .name = "Loop",
        .sunvox_type = "Loop",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
        .accepts_notes = true,
    };

    enum Controller : std::uint8_t {
        volume,
        delay,
        stereo,
        repeats,
        mode,
        unit,
        max_buffer,
        on_note,
        old_range,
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
    /// Begins to record.
    void restart() noexcept;
    /// False if it is turned off.
    bool render(const Segment& segment, const Timing& timing) noexcept;
    [[nodiscard]] std::uint32_t length(const Timing& timing) const noexcept;

    PrepareInfo info_;
    /// The left channel, then the right one, with `capacity_` frames each. It can be large, so it
    /// is never cleared: `filled_` tells what is valid. The system hands it out as it is used.
    std::unique_ptr<float[], Free> memory_;
    std::uint32_t capacity_ = 0; ///< Frames.
    std::uint32_t filled_ = 0;   ///< What was recorded. The rest counts as silence.
    std::uint32_t position_ = 0;
    std::int32_t repeat_ = 0;                ///< 0 while recording.
    bool fade_in_ = false;                   ///< The recording follows a repeat.
    std::array<float, max_channels> last_{}; ///< The end of that repeat.
    SmoothValue gain_;
};

} // namespace tracker::modules
