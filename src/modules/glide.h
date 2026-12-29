#pragma once

#include "modules/basic_module.h"
#include "modules/event_tools.h"

namespace tracker::modules {

/// Passes notes on, and slides from each to the next.
class Glide final : public BasicModule<Glide, 10> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "glide",
        .name = "Glide",
        .sunvox_type = "Glide",
        .version = 1,
        .category = Category::misc,
        .accepts_notes = true,
        .sends_events = true,
        .sends_notes = true,
    };

    enum Controller : std::uint8_t {
        response,
        rate,
        reset_on_first,
        polyphony,
        pitch,
        pitch_scale,
        reset_notes,
        octaves,
        multiply,
        divide,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    /// Notes that follow each other.
    struct Line {
        std::uint64_t lane = 0;
        NoteId note = 0;       ///< 0 if the line was never used.
        std::uint64_t age = 0; ///< Higher is newer.
        /// The note as it came in. Without polyphony, the latest one that is held.
        std::int32_t input = 0;
        std::int32_t target = 0;
        double current = 0.0;
        std::int32_t sent = 0;
        bool held = false;
    };

    void handle(const Event& event, EventOutput& output) noexcept;
    void start(const Event& event, EventOutput& output) noexcept;
    /// Plays a note on the only line, which slides on if another note is still held there.
    void start_mono(const Event& event, EventOutput& output) noexcept;
    void begin(Line& line, const Event& event, bool slides, EventOutput& output) noexcept;
    void release_all(std::uint32_t offset, EventOutput& output) noexcept;
    void step(std::uint32_t offset, EventOutput& output) noexcept;
    /// Sends the pitch if it changed.
    static void send_pitch(Line& line, std::uint32_t offset, EventOutput& output) noexcept;
    [[nodiscard]] Line* find(NoteId note) noexcept;
    [[nodiscard]] Line& line_for(std::uint64_t lane) noexcept;
    /// Applies the settings that move all notes.
    [[nodiscard]] std::int32_t moved(std::int32_t note) const noexcept;

    std::array<Line, 64> lines_{}; ///< Without polyphony, only the first one is used.
    HeldNotes held_;               ///< Without polyphony, with the notes as they came in.
    std::size_t last_line_ = 0;    ///< The one that began last. New ones slide from its pitch.
    std::uint64_t last_age_ = 0;
    std::uint32_t sample_rate_ = 44100;
    StepClock clock_;
};

} // namespace tracker::modules
