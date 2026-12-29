#pragma once

#include "modules/basic_module.h"
#include "modules/random.h"

namespace tracker::modules {

/// Passes notes on to other modules, to all of them or to one at a time, and changes them on the
/// way.
class MultiSynth final : public BasicModule<MultiSynth, 17> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "multisynth",
        .name = "MultiSynth",
        .sunvox_type = "MultiSynth",
        .version = 1,
        .category = Category::misc,
        .accepts_notes = true,
        .sends_events = true,
        .sends_notes = true,
    };

    enum Controller : std::uint8_t {
        transpose,
        random_pitch,
        velocity,
        finetune,
        random_phase,
        random_velocity,
        phase,
        curve2_influence,
        static_note,
        ignore_silent,
        trigger,
        missed_note_offs,
        round_note,
        round_pitch,
        record_scale,
        note_difference,
        output_mode,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    MultiSynth();
    void load_data(std::span<const DataBlock> blocks, std::vector<std::string>& issues) override;
    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    static constexpr std::size_t keys = 128;
    static constexpr std::size_t velocities = 257;

    struct Voice {
        NoteId note = 0;       ///< 0 if the voice was never used.
        std::uint64_t age = 0; ///< Higher is newer.
        std::uint32_t port = 0;
        std::int32_t key = 0;
        std::int32_t start = 0;     ///< The note as it came in.
        std::int32_t deviation = 0; ///< Chosen at random.
        std::int32_t reduction = 0; ///< Of the velocity, at random. automation_max is all of it.
        bool held = false;
    };

    void handle(const Event& event, EventOutput& output) noexcept;
    void start(const Event& event, EventOutput& output) noexcept;
    void release(Voice& voice, std::uint32_t offset, EventOutput& output) noexcept;
    [[nodiscard]] Voice* find(NoteId note) noexcept;
    [[nodiscard]] Voice& free_voice() noexcept;
    [[nodiscard]] std::uint32_t choose_port(const Event& event, std::int32_t key,
                                            const EventOutput& output) noexcept;
    [[nodiscard]] std::int32_t output_note(const Voice& voice, std::int32_t note) const noexcept;
    [[nodiscard]] std::int32_t output_velocity(const Voice& voice,
                                               std::int32_t velocity) const noexcept;
    /// Follows the pitch curve, also between its points and beyond its ends.
    [[nodiscard]] std::int32_t curve_at(std::int32_t note) const noexcept;
    /// Adds a note to the scale, and makes a pitch curve that leads to the nearest note in it.
    void add_to_scale(std::int32_t key) noexcept;

    std::array<std::int32_t, keys> velocity_by_key_{};            ///< Up to 255.
    std::array<std::int32_t, velocities> velocity_by_velocity_{}; ///< Up to 255.
    std::array<std::int32_t, keys> note_by_key_{};                ///< In 1/256 semitones.
    std::array<Voice, 128> voices_{};
    std::uint64_t last_age_ = 0;
    std::uint32_t scale_ = 0; ///< The recorded notes, one bit each from C on.
    std::size_t next_port_ = 0;
    std::size_t last_port_ = static_cast<std::size_t>(-1);
    Random random_;
};

} // namespace tracker::modules
