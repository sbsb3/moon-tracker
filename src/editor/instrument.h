#pragma once

#include "core/project.h"
#include "editor/module_types.h"
#include "formats/sound.h"
#include "formats/xi_reader.h"
#include "modules/sampler.h"
#include "modules/spectravoice.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/// Editing of the data that Sampler and SpectraVoice modules keep. See modules/sampler.h for the
/// blocks. Whatever these functions don't know stays as it is.
namespace tracker::editor {

inline constexpr std::string_view input_type = "Input";
inline constexpr std::string_view sampler_type = "Sampler";
inline constexpr std::string_view spectravoice_type = "SpectraVoice";

enum class LoopMode : std::uint8_t { off, forward, ping_pong };

struct SampleInfo {
    std::uint32_t frames = 0;
    LoopMode loop = LoopMode::off;
    std::uint32_t loop_start = 0;
    std::uint32_t loop_length = 0;
    std::int32_t volume = 64;       ///< Up to 64.
    std::int32_t finetune = 0;      ///< -128 to 127; 128 would be a semitone.
    std::int32_t panning = 128;     ///< 0 to 255.
    std::int32_t relative_note = 0; ///< -128 to 127.

    bool operator==(const SampleInfo&) const = default;
};

enum class SampleFormat : std::uint8_t { int8, int16, float32 };

struct Sample {
    SampleInfo info;
    SampleFormat format = SampleFormat::int16;
    std::uint32_t channels = 1;
    std::vector<float> values; ///< Interleaved; full scale is 1.

    [[nodiscard]] std::size_t frames() const noexcept { return values.size() / channels; }
};

/// Gives a Sampler an instrument without samples if it has none. Notes fade out shortly after
/// they end.
void make_instrument(core::Module& module);

/// Places for samples; some can be empty.
[[nodiscard]] std::size_t sample_count(const core::Module& module);
/// Nothing if the place is empty or damaged.
[[nodiscard]] std::optional<Sample> read_sample(const core::Module& module, std::size_t number);
/// Replaces a sample, or adds one if `number` is sample_count(). False if there are too many or
/// the sample is empty. Fixes a loop that leaves the sample.
bool write_sample(core::Module& module, std::size_t number, const Sample& sample);

/// Notes above the last of them play the same sample as that one.
inline constexpr std::size_t instrument_notes = 96;
/// The number of the sample that each note plays, from C-0 on. There may be no such sample.
[[nodiscard]] std::array<std::uint8_t, instrument_notes>
samples_of_notes(const core::Module& module);
/// Lets the notes from `first` to `last` play this sample.
bool use_for_notes(core::Module& module, std::size_t number, std::size_t first, std::size_t last);
/// Lets every note play this sample.
bool use_for_all_notes(core::Module& module, std::size_t number);

/// In the order of their blocks. The last four move controllers of the effect inside.
enum class EnvelopeKind : std::uint8_t {
    volume,
    panning,
    pitch,
    effect_1,
    effect_2,
    effect_3,
    effect_4
};
inline constexpr std::size_t envelope_kinds = 7;
[[nodiscard]] constexpr bool is_for_effect(EnvelopeKind kind) {
    return kind >= EnvelopeKind::effect_1;
}
using EnvelopePoint = modules::Sampler::EnvelopePoint;
inline constexpr std::size_t max_envelope_points = modules::Sampler::max_envelope_points;
inline constexpr std::int32_t max_envelope_level = 64; ///< For volume and panning.
/// For the others. An eighth of a semitone in a pitch envelope, whose middle changes nothing.
inline constexpr std::int32_t max_fine_level = 1024;
[[nodiscard]] constexpr std::int32_t top_level(EnvelopeKind kind) {
    return kind == EnvelopeKind::volume || kind == EnvelopeKind::panning ? max_envelope_level
                                                                         : max_fine_level;
}
/// The latest place for a point that is offered. Files can have later ones.
inline constexpr std::int32_t max_envelope_tick = 4096;

struct Envelope {
    bool on = false;
    bool sustained = false; ///< Waits at a point until the note ends.
    bool looped = false;
    std::vector<EnvelopePoint> points; ///< In order. The first one can only be moved up and down.
    std::size_t sustain = 0;           ///< Numbers of points.
    std::size_t loop_start = 0;
    std::size_t loop_end = 0;
    std::int32_t top = max_envelope_level; ///< The highest level; see top_level().
    std::int32_t gain = 100;               ///< In percent, up to 255.
    std::int32_t velocity_influence = 0;   ///< In percent.
    /// What it moves in the effect, by its SunVox number. The effect is there even if an envelope
    /// that is on moves nothing.
    std::uint32_t controller = no_controller;

    static constexpr std::uint32_t no_controller = 256;

    bool operator==(const Envelope&) const = default;
};

/// Has one point at least: an envelope without any is turned off, and begins with a simple shape.
[[nodiscard]] Envelope read_envelope(const core::Module& module, EnvelopeKind kind);
/// False if there are no points, too many of them, or some out of order. An envelope that the
/// instrument's block has no room for gets a block of its own. An instrument of SunVox 1.3b is then
/// played as in SunVox 2.
bool write_envelope(core::Module& module, EnvelopeKind kind, const Envelope& envelope);

/// Returns the new point's number, or nothing if there are enough of them or one is already there.
std::optional<std::size_t> insert_point(Envelope& envelope, EnvelopePoint point);
/// In the middle between a point and the next one, or some ticks after the last one.
std::optional<std::size_t> insert_point_after(Envelope& envelope, std::size_t number);
/// Two points always stay.
bool remove_point(Envelope& envelope, std::size_t number);
/// The first and last tick to which a point can be moved without passing its neighbours.
[[nodiscard]] std::pair<std::int32_t, std::int32_t> point_range(const Envelope& envelope,
                                                                std::size_t number);
/// Goes as far as it can.
void move_point(Envelope& envelope, std::size_t number, EnvelopePoint to);
/// The other end of the loop moves along if it has to.
void set_loop_start(Envelope& envelope, std::size_t number);
void set_loop_end(Envelope& envelope, std::size_t number);

/// Whether a module can be the effect inside a Sampler: it changes the sound that it gets.
[[nodiscard]] bool can_be_effect(const modules::Descriptor& descriptor);
/// The file of the effect inside a Sampler. Empty if there is none.
[[nodiscard]] std::span<const std::byte> effect_file(const core::Module& module);
/// Nothing if there is none, or if it can't be read.
[[nodiscard]] std::optional<core::Module> read_effect(const core::Module& module);
/// Puts a module into a Sampler. One of another type than before gets new envelopes, of which the
/// first is on but moves nothing, because the effect isn't used without one that is on. Returns why
/// that isn't possible, or nothing. The Sampler is unchanged then.
[[nodiscard]] std::string write_effect(core::Module& module, const core::Module& effect);
/// Together with its envelopes. False if there is none.
bool remove_effect(core::Module& module);
/// Whether an envelope for it is on.
[[nodiscard]] bool uses_effect(const core::Module& module);

/// What holds for all samples of a Sampler.
struct InstrumentSettings {
    std::int32_t volume = 64;       ///< Up to 64.
    std::int32_t finetune = 0;      ///< -128 to 127; 128 would be a semitone.
    std::int32_t relative_note = 0; ///< -128 to 127.
    std::int32_t fadeout = 0;       ///< Up to 65535. 32768 ends a released note within a tick.
    std::int32_t vibrato_type = 0;  ///< Sine, ramp, square, or none.
    std::int32_t vibrato_sweep = 0; ///< Up to 255, like the next ones. How slowly it begins.
    std::int32_t vibrato_depth = 0;
    std::int32_t vibrato_rate = 0;

    bool operator==(const InstrumentSettings&) const = default;
};
[[nodiscard]] InstrumentSettings read_instrument_settings(const core::Module& module);
void write_instrument_settings(core::Module& module, const InstrumentSettings& settings);

/// Tuned so that the note C5 plays the file at its own speed.
[[nodiscard]] Sample sample_from_sound(formats::Sound sound);

/// Puts what a Sampler has recorded into its first place, with one channel or two interleaved. The
/// other samples and the envelopes stay. False if there is no sound.
bool store_recording(core::Module& module, const modules::SoundFormat& format,
                     std::vector<float> values);

/// Replaces the whole instrument of a Sampler with that of an XI file. Like SunVox, it leaves out
/// the volumes in the file: all of them become 64.
void write_instrument(core::Module& module, const formats::XiInstrument& instrument);

enum class SampleEdit : std::uint8_t { crop, cut, silence, reverse, normalize, fade_in, fade_out };
/// Changes the frames from `first` up to `end`. False if there is nothing to do. A loop is moved
/// with the sound around it, and turned off if none of it is left.
bool edit_sample(Sample& sample, SampleEdit edit, std::size_t first, std::size_t end);

using Harmonic = modules::SpectraVoice::Harmonic;
inline constexpr std::size_t harmonic_count = modules::SpectraVoice::max_harmonics;
inline constexpr std::int32_t max_harmonic_frequency = modules::SpectraVoice::top_frequency;
inline constexpr std::int32_t max_harmonic_level = 255; ///< For volume and width.
using Harmonics = std::array<Harmonic, harmonic_count>;

[[nodiscard]] Harmonics read_harmonics(const core::Module& module);
void write_harmonics(core::Module& module, const Harmonics& harmonics);

/// Turns on a silent harmonic, with this frequency and volume and the width and shape of `like`.
/// Returns its number, or nothing if all of them sound.
std::optional<std::size_t> add_harmonic(Harmonics& harmonics, std::int32_t frequency,
                                        std::int32_t volume, std::size_t like);
/// The width with which a harmonic ends at a frequency above or below its own.
[[nodiscard]] std::int32_t width_reaching(const Harmonic& harmonic, std::int32_t frequency);

/// A picture of a spectrum goes from 20 Hz, at place 0, to 22050 Hz, at place 1. Every octave is
/// equally wide.
[[nodiscard]] double place_of_frequency(double frequency);
[[nodiscard]] std::int32_t frequency_at_place(double place);
/// The loudest part of these harmonics in each column of such a picture, up to 255.
[[nodiscard]] std::vector<std::int32_t> draw_spectrum(std::span<const Harmonic> harmonics,
                                                      std::size_t columns);

} // namespace tracker::editor
