#pragma once

#include "core/project.h"
#include "modules/basic_module.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace tracker::modules {

/// Plays recorded sounds with envelopes, like an XM instrument. Envelopes, and with them every
/// change of volume, advance once per tick.
class Sampler final : public BasicModule<Sampler, 19> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "sampler",
        .name = "Sampler",
        .sunvox_type = "Sampler",
        .version = 1,
        .category = Category::synth,
        .audio_inputs = 2, ///< Only to record them.
        .audio_outputs = 2,
        .accepts_notes = true,
    };

    enum Controller : std::uint8_t {
        volume,
        panning,
        interpolation,
        volume_interpolation,
        polyphony,
        record_threshold, ///< In 1/10000 of the full scale.
        tick_length,      ///< 128 is a tick of the song.
        record,           ///< See Recording.
        reverse,
        attack,
        release,
        ignore_velocity,
        exact_pitch,
        record_on_play,
        record_until_stop,
        record_mono,
        record_reduced, ///< With half the sample rate.
        record_16_bits,
        old_voices, ///< Released voices aren't taken first. Only in songs begun before 2.1.3.1.
        controller_count
    };

    enum Interpolation : std::uint8_t { none, linear, cubic };

    /// Values of the controller `record`. Only a change starts something: a stored one doesn't.
    enum Recording : std::uint8_t { stopped, paused, running };

    static constexpr std::size_t max_voices = 32;

    struct EnvelopePoint {
        std::int32_t tick = 0;
        std::int32_t level = 0; ///< Up to 64, or in an envelope with its own block 32768.

        bool operator==(const EnvelopePoint&) const = default;
    };
    static constexpr std::size_t max_envelope_points = 12; ///< In the instrument's block.
    /// In an instrument that has its envelopes tick by tick as well.
    static constexpr std::size_t stored_ticks = 512;
    /// The levels tick by tick up to the last point; 1024 is the highest. Stops at a point that
    /// lies before the previous one.
    [[nodiscard]] static std::vector<std::uint16_t>
    envelope_levels(std::span<const EnvelopePoint> points);

    static const std::array<ControllerInfo, controller_count> controller_info;

    /// SunVox 2 has a block for each envelope, which then counts instead of what the instrument
    /// says: a volume, a panning and a pitch envelope.
    static constexpr std::uint32_t options_block = 0x101;
    static constexpr std::uint32_t envelope_blocks = 0x102;
    /// Four envelopes for the controllers of an effect inside the Sampler, and that effect.
    static constexpr std::uint32_t effect_envelope_blocks = 0x105;
    static constexpr std::size_t effect_envelopes = 4;
    static constexpr std::uint32_t effect_block = 0x10A;
    /// Data block with the option for old songs. SunVox has none, so it is far from its own.
    static constexpr std::uint16_t old_block = 0x180;
    static constexpr std::size_t envelope_header = 20; ///< Bytes before the points.

    /// Block 0 is the instrument. Sample n has its properties in block 2n + 1 and its sound in
    /// block 2n + 2.
    void load_data(std::span<const DataBlock> blocks, std::vector<std::string>& issues) override;
    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] std::vector<std::string> issues() const override { return effect_issues_; }
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    struct Sample {
        std::int64_t length = 0; ///< Frames; 0 if there is no sound.
        std::int64_t loop_start = 0;
        std::int64_t loop_length = 0; ///< 0 without a loop.
        bool forward = false;         ///< The loop starts again at its beginning.
        bool ping_pong = false;       ///< The loop changes its direction at both ends.
        bool leaves_loop = false;     ///< When the note is released.
        std::int32_t volume = 0;      ///< 64 is unity.
        std::int32_t finetune = 0;    ///< 128 is a semitone.
        std::int32_t panning = 0;
        std::int32_t relative_note = 0;
        std::size_t channels = 1;
        /// Interleaved. Only one of the two is used.
        std::vector<std::int16_t> integers;
        std::vector<float> floats;
    };

    struct Envelope {
        [[nodiscard]] std::int32_t at(std::uint32_t tick) const noexcept {
            return tick < levels.size() ? levels[tick] : 0;
        }

        bool on = false;
        bool sustained = false;
        bool looped = false;
        std::uint32_t sustain = 0; ///< Positions in ticks.
        std::uint32_t loop_start = 0;
        std::uint32_t loop_end = 0;
        std::uint32_t end = 0;
        std::int32_t gain = 100;             ///< In percent.
        std::int32_t velocity_influence = 0; ///< In percent.
        std::vector<std::uint16_t> levels;   ///< By tick; 32768 is the highest.
    };

    /// Moves a controller of the effect inside.
    struct EffectEnvelope {
        Envelope envelope;
        std::size_t number = 0; ///< Of the controller, counted from 0.
        /// The place in the effect's list, if it has such a controller that can move.
        std::optional<std::uint16_t> controller;
    };

    /// Where a voice is in such an envelope.
    struct EffectPlace {
        std::uint32_t tick = 0;
        std::int32_t glide_from = 0; ///< At both ends of the tick, with 16 bits.
        std::int32_t glide_to = 0;
        std::int32_t value = 0; ///< From 0 to automation_max.
    };

    struct Vibrato {
        std::int32_t type = 0;
        std::int32_t sweep = 0;
        std::int32_t depth = 0;
        std::int32_t rate = 0;
    };

    struct Voice {
        NoteId note = 0;
        bool playing = false;
        bool held = false;
        bool backwards = false;
        bool reverse = false;     ///< Its own setting, whose changes turn it around.
        bool inside_loop = false; ///< It has turned or wrapped, or began at the loop's end.
        std::int32_t ending = 0;  ///< Its level while it ends without an envelope, or 0.
        std::int32_t blend = 0;   ///< The share of the note whose voice it took.
        std::array<float, max_channels> before{}; ///< The last sound of that one.
        std::array<float, max_channels> latest{};
        bool fresh = false; ///< Before its first tick.
        std::size_t sample = 0;
        std::int32_t velocity = 0;
        std::int32_t panning = 0;
        std::int64_t position = 0; ///< 16 fractional bits.
        std::int64_t step = 0;
        std::int32_t pitch = 0;
        std::int32_t pitch_offset = 0; ///< From the note's pitch to the sample's.
        std::int64_t tick_pitch = 0;   ///< Without the envelope.
        std::int32_t glide_from = 0;   ///< What the envelope adds at both ends of the tick.
        std::int32_t glide_to = 0;
        std::uint64_t tick_position = 0; ///< With 8 fractional bits. For finer levels.
        std::uint32_t volume_tick = 0;
        std::uint32_t panning_tick = 0;
        std::uint32_t pitch_tick = 0;
        std::int32_t fade = 0; ///< Up to 65536. Rises in the attack and falls in the release.
        std::int32_t vibrato_phase = 0;
        std::int32_t vibrato_sweep = 0;
        /// Gains have 12 fractional bits. Unity is 512, or 16384 with finer levels.
        std::array<std::int32_t, max_channels> gain{};
        std::array<std::int32_t, max_channels> gain_step{};
        std::array<std::int32_t, max_channels> gain_target{}; ///< Without fractional bits.
        std::uint32_t ramp = 0;                               ///< Frames left with a changing gain.
        std::array<EffectPlace, effect_envelopes> effect{};
        bool effect_moved = false; ///< The effect hasn't got the values yet.
        bool effect_stops = false; ///< It couldn't begin again, so it has to stop its sound.
    };

    static void read_envelope(Envelope& envelope, std::span<const std::byte> instrument,
                              bool for_panning);
    [[nodiscard]] static std::vector<std::uint16_t>
    fine_envelope_levels(std::span<const EnvelopePoint> points);
    /// From a block of its own.
    static bool read_envelope(Envelope& envelope, std::span<const std::byte> block);
    void read_effect(std::span<const DataBlock> blocks, std::vector<std::string>& issues);
    void read_newer_envelopes(std::span<const DataBlock> blocks, std::vector<std::string>& issues);
    static bool read_sample(Sample& sample, std::span<const std::byte> header,
                            std::span<const std::byte> sound);

    /// Makes a copy of the effect for each voice.
    void make_effects(const PrepareInfo& info);
    [[nodiscard]] std::unique_ptr<Module> make_effect(const PrepareInfo& info,
                                                      std::vector<std::string>& issues) const;
    /// How many voices there are now. Those without a copy of the effect aren't used.
    [[nodiscard]] std::int32_t voice_count() const noexcept;
    [[nodiscard]] Module* effect_of(const Voice& voice) noexcept;

    void handle(const Event& event) noexcept;
    void set_recording(std::int32_t state) noexcept;
    /// Starts and stops a recording with the song, if it should.
    void follow_song(bool playing) noexcept;
    void record_input(const Segment& segment) noexcept;
    /// Renders a segment and the ticks in it.
    void play(Voice& voice, std::uint64_t& position, std::uint64_t length,
              const Segment& segment) noexcept;
    void note_on(const Event& event) noexcept;
    void release_voice(Voice& voice) const noexcept;
    static void set_reverse(Voice& voice, bool reverse) noexcept;
    void set_pitch(Voice& voice, std::int64_t pitch) const noexcept;
    /// Moves the envelopes of a voice on by one tick.
    void tick(Voice& voice, std::int32_t tick_frames) noexcept;
    [[nodiscard]] std::int32_t volume_envelope(Voice& voice) const noexcept;
    [[nodiscard]] std::int32_t panning_envelope(Voice& voice) const noexcept;
    /// A level of an envelope with its gain and velocity influence, both in percent.
    [[nodiscard]] static std::int32_t scaled(std::int32_t level, std::int32_t gain,
                                             std::int32_t influence, const Voice& voice) noexcept;
    /// The level of an envelope that can go both ways, and the step to its next tick.
    [[nodiscard]] static std::int32_t follow(const Envelope& envelope, const Voice& voice,
                                             std::uint32_t& tick) noexcept;
    /// The value for a controller of the effect, and the step to the next tick.
    [[nodiscard]] static std::int32_t follow_effect(const Envelope& envelope, const Voice& voice,
                                                    std::uint32_t& tick) noexcept;
    [[nodiscard]] std::int32_t vibrato(Voice& voice) const noexcept;
    /// Moves the envelopes of the effect on by one tick. The first tick of a note also starts the
    /// effect anew.
    void tick_effect(Voice& voice, bool first) noexcept;
    /// The share of the level in the frame that comes, in 1/full_level. Moves the ramps on.
    [[nodiscard]] std::int32_t advance_level(Voice& voice) const noexcept;
    /// Adds a frame to the output, after its gain.
    static void put(Voice& voice, std::size_t channel, float value, std::int32_t fade,
                    float& output) noexcept;
    /// Returns the number of frames before the sound ended. If it is `plain`, they replace what is
    /// in the outputs, without any gain.
    template <typename ValueAt>
    std::uint32_t render(Voice& voice, const Sample& sample,
                         std::array<float*, max_channels> outputs, std::uint32_t frames, bool plain,
                         ValueAt value_at) noexcept;
    std::uint32_t render(Voice& voice, std::array<float*, max_channels> outputs,
                         std::uint32_t frames, bool plain) noexcept;
    void render_with_effect(Voice& voice, std::array<float*, max_channels> outputs,
                            std::uint32_t frames) noexcept;

    static constexpr std::uint32_t effect_chunk = 256;
    using EffectBuffer = std::array<std::array<float, effect_chunk>, max_channels>;

    PrepareInfo info_;
    Timing timing_; ///< During process().

    SoundOutput* sound_output_ = nullptr; ///< Only during process().
    bool taking_ = false;                 ///< A recording was started, and hasn't ended.
    bool listening_ = false;              ///< It isn't paused.
    bool heard_ = false;                  ///< The threshold was reached.
    std::uint32_t stride_ = 1;            ///< Of the frames that are kept.
    bool mono_ = false;
    std::uint32_t skip_ = 0;          ///< Frames before the next one that is kept.
    std::optional<bool> song_played_; ///< In the block before.

    std::int32_t fade_step_ = 1; ///< Per frame, for notes without an envelope and taken voices.
    std::uint64_t shortest_tick_ = 0; ///< In SunVox 2; with 8 fractional bits.
    VoicePool<Voice, max_voices> voices_;
    std::uint64_t tick_position_ = 0; ///< Of all voices, without finer levels.
    bool tick_due_ = false;           ///< A new note starts a tick at once.

    std::vector<Sample> samples_;
    std::array<std::uint8_t, 128> sample_of_note_{};
    Envelope volume_envelope_;
    Envelope panning_envelope_;
    Envelope pitch_envelope_;
    /// The levels are 32 times finer, and the ticks have fractions. False for instruments without
    /// blocks for their envelopes, which sound as in SunVox 1.3b.
    bool fine_ = false;
    Vibrato vibrato_;

    std::unique_ptr<const core::Module> effect_; ///< Null without one, or if nothing moves it.
    std::array<EffectEnvelope, effect_envelopes> effect_envelopes_;
    std::vector<std::unique_ptr<Module>> effects_; ///< By voice.
    bool effect_is_silent_ = false;                ///< It is a synth, which nobody plays.
    std::vector<std::string> effect_issues_;
    EffectBuffer effect_input_{};
    EffectBuffer effect_output_{};

    std::int32_t fadeout_ = 0; ///< Per tick, after the release.
    std::int32_t instrument_volume_ = 64;
    std::int32_t instrument_finetune_ = 0;
    std::int32_t instrument_relative_note_ = 0;
};

} // namespace tracker::modules
