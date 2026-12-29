#pragma once

#include "modules/basic_module.h"
#include "modules/envelope.h"

namespace tracker::modules {

/// An envelope that notes or its "State" controller start. It comes out as a signal of its own, or
/// changes the level of the input.
class Adsr final : public BasicModule<Adsr, 15> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "adsr",
        .name = "ADSR",
        .sunvox_type = "ADSR",
        .version = 1,
        .category = Category::misc,
        .audio_inputs = 2,
        .audio_outputs = 2,
        .accepts_notes = true, // They start and stop the envelope.
    };

    enum Controller : std::uint8_t {
        volume,
        attack,
        decay,
        sustain_level,
        release,
        attack_curve,
        decay_curve,
        release_curve,
        sustain,
        pedal,
        state,
        on_note_on,
        on_note_off,
        mode,
        smooth,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    struct Held {
        NoteId note = 0;
        std::uint64_t lane = 0;
    };

    void handle(const Event& event) noexcept;
    void change(const Event& event) noexcept;
    void render(const Segment& segment) noexcept;
    [[nodiscard]] EnvelopeSettings envelope_settings() const noexcept;

    void note_on(const Event& event) noexcept;
    void note_off(NoteId note) noexcept;
    /// Takes a note out of the list. False if it wasn't there.
    bool forget(NoteId note) noexcept;
    /// Lets the note off that waits take effect.
    void settle() noexcept;

    void start() noexcept;
    void stop() noexcept;

    std::uint32_t sample_rate_ = 44100;
    Envelope envelope_;
    SmoothVolume volume_;
    float share_ = 0.0F;           ///< For volume_.
    bool waits_for_pedal_ = false; ///< Stopped, but the pedal holds it.
    bool started_by_note_ = false;

    std::array<Held, 256> held_{};
    std::size_t held_count_ = 0;
    /// A note off that may belong to a new note on the same track, which replaces the old one.
    NoteId waiting_off_ = 0;
};

} // namespace tracker::modules
