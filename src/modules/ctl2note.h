#pragma once

#include "modules/basic_module.h"

namespace tracker::modules {

/// Plays notes that follow the value of its first controller.
class Ctl2Note final : public BasicModule<Ctl2Note, 10> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "ctl2note",
        .name = "Ctl2Note",
        .sunvox_type = "Ctl2Note",
        .version = 1,
        .category = Category::misc,
        .sends_events = true,
        .sends_notes = true,
    };

    enum Controller : std::uint8_t {
        pitch,
        first_note,
        range,
        transpose,
        finetune,
        velocity,
        state,
        note_on,
        note_off,
        record,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    void change(const Event& event, EventOutput& output) noexcept;
    void start(std::uint32_t offset, EventOutput& output) noexcept;
    void release(std::uint32_t offset, EventOutput& output) noexcept;
    /// Slides the note that sounds to the present pitch.
    void move(std::uint32_t offset, EventOutput& output) noexcept;
    [[nodiscard]] std::int32_t note() const noexcept;

    NoteId last_note_ = 0;
    std::int32_t sent_ = 0; ///< Pitch of the note that sounds.
    bool sounding_ = false;
};

} // namespace tracker::modules
