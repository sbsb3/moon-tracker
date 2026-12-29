#pragma once

#include "modules/basic_module.h"
#include "modules/event_tools.h"

namespace tracker::modules {

/// Turns the pitch of notes into changes of a controller.
class Pitch2Ctl final : public BasicModule<Pitch2Ctl, 7> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "pitch2ctl",
        .name = "Pitch2Ctl",
        .sunvox_type = "Pitch2Ctl",
        .version = 1,
        .category = Category::misc,
        .accepts_notes = true,
        .sends_events = true,
        .sends_values = true,
    };

    enum Controller : std::uint8_t {
        mode,
        note_off_action,
        first_note,
        range,
        out_min,
        out_max,
        out_controller,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    /// From 0 to automation_max.
    [[nodiscard]] static std::int32_t hertz_of(std::int32_t pitch) noexcept;
    /// In the mode "pitch".
    [[nodiscard]] std::int32_t level_of(std::int32_t pitch) const noexcept;

    HeldNotes notes_; ///< With their pitch.
};

} // namespace tracker::modules
