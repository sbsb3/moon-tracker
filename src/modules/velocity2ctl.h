#pragma once

#include "modules/basic_module.h"
#include "modules/event_tools.h"

namespace tracker::modules {

/// Turns the velocity of notes into changes of a controller.
class Velocity2Ctl final : public BasicModule<Velocity2Ctl, 5> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "velocity2ctl",
        .name = "Velocity2Ctl",
        .sunvox_type = "Velocity2Ctl",
        .version = 1,
        .category = Category::misc,
        .accepts_notes = true,
        .sends_events = true,
        .sends_values = true,
    };

    enum Controller : std::uint8_t {
        note_off_action,
        out_min,
        out_max,
        out_offset,
        out_controller,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    HeldNotes notes_; ///< With their velocity.
};

} // namespace tracker::modules
