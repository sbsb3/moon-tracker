#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

/// The interface shared by every kind of module.
namespace tracker::modules {

/// Audio channels per port. Modules may use fewer.
inline constexpr std::size_t max_channels = 2;

/// Automation values run from 0 to this, whatever the controller's own range.
inline constexpr std::int32_t automation_max = 0x8000;

/// Pitch values: 256 units per semitone, and lower values are higher notes. This is the lowest
/// note, and the pitch of a zero-based note n is pitch_base - n * 256.
inline constexpr std::int32_t pitch_base = 30720;

inline constexpr std::int32_t max_velocity = 256;

/// Identifies one played note for as long as the engine lives. Zero is no note.
using NoteId = std::uint64_t;

enum class Category : std::uint8_t { synth, effect, misc };

struct Descriptor {
    std::string_view id; ///< Permanent once released.
    std::string_view name;
    std::string_view sunvox_type; ///< Type name in SunVox files; empty if there is none.
    std::uint32_t version = 1;
    Category category = Category::effect;
    std::uint8_t audio_inputs = 0; ///< Channels.
    std::uint8_t audio_outputs = 0;
    bool accepts_notes = false;
    bool sends_events = false; ///< To the modules that it is linked to.
    bool sends_notes = false;  ///< Notes are among them.
    bool sends_values = false; ///< Changes of controllers are among them.
    /// The controllers aren't known before load_data(). See Module::shared_controllers().
    bool controllers_from_data = false;
    bool separate_inputs = false; ///< It gets ProcessArgs::links.
};

enum class Scaling : std::uint8_t {
    level,   ///< Automation covers the whole range.
    numeric, ///< Automation gives the value itself.
};

enum class Scope : std::uint8_t {
    module,
    voice, ///< A single note can have its own value.
};

/// Where SunVox stores a setting that isn't among its controllers: some bits in a block of the
/// module's data, counted from the lowest one of a byte.
struct OptionBits {
    std::uint16_t block = 0;
    std::uint8_t byte = 0;
    std::uint8_t bit = 0;
    std::uint8_t count = 0; ///< At most 8. 0 for ordinary controllers.
};

struct ControllerInfo {
    std::string_view id; ///< Permanent once released.
    std::string_view name;
    std::string_view unit;
    std::int32_t min = 0;
    std::int32_t max = 0;
    std::int32_t initial = 0;
    Scaling scaling = Scaling::level;
    Scope scope = Scope::module;
    std::uint8_t sunvox_number = 0; ///< 1-based number in SunVox files, or 0.
    bool needs_prepare = false;     ///< Changing it has no effect before the next prepare().
    /// The value that people see as 0. SunVox stores settings with a sign from their minimum up.
    std::int32_t zero = 0;
    /// If it has any, sunvox_number is only for automation, or 0 if there is none.
    OptionBits option{};
    /// The largest value that a project may hold, if that is beyond what automation reaches.
    std::int32_t highest = 0;
    /// If another controller sets the unit of this one, `max` for each of its values. The `max`
    /// above is that of the first one.
    std::span<const std::int32_t> unit_maxima{};
    std::uint16_t unit_controller = 0; ///< Index of the other one.
    /// If `min` differs between units too, as many values as in `unit_maxima`. The `min` above is
    /// then the lowest of them.
    std::span<const std::int32_t> unit_minima{};
    /// How far below `min` a value of a project may lie, because it is allowed in another unit.
    std::int32_t below = 0;
    /// If a third controller can turn the units' ranges off: its index, and the range that counts
    /// while it isn't 0. No such controller if the maximum is 0.
    std::uint16_t fixed_range_controller = 0;
    std::int32_t fixed_min = 0;
    std::int32_t fixed_max = 0;
    bool inverted = false; ///< Automation counts from `max` down. Only for a switch.
    /// As needs_prepare, but only if the module has a data block of this number. 0 for never.
    std::uint16_t prepare_block = 0;

    [[nodiscard]] constexpr std::int32_t limit() const noexcept {
        return highest > max ? highest : max;
    }
    [[nodiscard]] constexpr bool contains(std::int64_t value) const noexcept {
        return value >= min - below && value <= limit();
    }
    /// The same controller with the range that it has because of others. `value_of` gives their
    /// values by index.
    template <typename ValueOf>
    [[nodiscard]] constexpr ControllerInfo in_unit(ValueOf value_of) const {
        auto result = *this;
        if (unit_maxima.empty()) {
            return result;
        }
        if (fixed_max != 0 && value_of(fixed_range_controller) != 0) {
            result.min = fixed_min;
            result.max = fixed_max;
        } else if (const std::int32_t setting = value_of(unit_controller);
                   setting >= 0 && static_cast<std::size_t>(setting) < unit_maxima.size()) {
            const auto place = static_cast<std::size_t>(setting);
            result.max = unit_maxima[place];
            result.min = place < unit_minima.size() ? unit_minima[place] : min;
        }
        result.below = below + result.min - min;
        return result;
    }

    /// Converts an automation value to this controller's range.
    [[nodiscard]] constexpr std::int32_t from_automation(std::int32_t value) const noexcept {
        if (scaling == Scaling::level) {
            const std::int64_t clamped =
                value < 0 ? 0 : (value > automation_max ? automation_max : value);
            return static_cast<std::int32_t>(min +
                                             (std::int64_t{max} - min) * clamped / automation_max);
        }
        const std::int32_t clamped = value < min ? min : (value > max ? max : value);
        return inverted ? min + max - clamped : clamped;
    }
};

/// Automation that sets a controller to a value, or to the next one that it can have. Rounded up,
/// as in SunVox, so that from_automation() gives the same value again.
[[nodiscard]] constexpr std::int32_t to_automation(const ControllerInfo& info,
                                                   std::int32_t value) noexcept {
    if (info.scaling != Scaling::level) {
        return std::clamp(value, 0, automation_max);
    }
    const std::int64_t range = std::int64_t{info.max} - info.min;
    const std::int64_t above = std::int64_t{value} - info.min;
    if (above <= 0) {
        return 0;
    }
    return above >= range ? automation_max
                          : static_cast<std::int32_t>((above * automation_max + range - 1) / range);
}

/// Controllers that depend on a module's data, with the texts that they refer to.
struct ControllerList {
    ControllerList() = default;
    ControllerList(const ControllerList&) = delete;
    ControllerList& operator=(const ControllerList&) = delete;

    std::vector<ControllerInfo> infos;
    std::deque<std::string> texts; ///< Its elements never move.
};

/// Reads an option from its block of data. Nothing if the block is too short.
[[nodiscard]] constexpr std::optional<std::int32_t> read_option(std::span<const std::byte> bytes,
                                                                OptionBits option) noexcept {
    const std::size_t last = option.byte + (option.bit + option.count - 1U) / 8U;
    if (option.count == 0 || last >= bytes.size()) {
        return std::nullopt;
    }
    std::uint32_t bits = std::to_integer<std::uint32_t>(bytes[option.byte]);
    if (last > option.byte) {
        bits |= std::to_integer<std::uint32_t>(bytes[last]) << 8U;
    }
    return static_cast<std::int32_t>(bits >> option.bit & ((1U << option.count) - 1U));
}

enum class EventType : std::uint8_t {
    note_on,          ///< value: pitch. Also uses `velocity` and `key`.
    note_off,         ///< Releases the note; it may keep sounding.
    pitch,            ///< value: pitch.
    velocity,         ///< Uses `velocity`.
    sample_offset,    ///< value: position in frames, or the phase; see phase_of().
    relative_offset,  ///< value: position in the sample or the phase, from 0 to automation_max.
    controller,       ///< value: in the controller's own range. Also uses `automation`.
    voice_controller, ///< As above, for one note. Only sent for controllers with voice scope.
    all_notes_off,
    stop, ///< Ends all sound at once.
};

struct Event {
    EventType type = EventType::stop;
    std::uint16_t controller = 0; ///< Index into controllers().
    std::uint32_t offset = 0;     ///< Frame within the block at which the event takes effect.
    std::int32_t value = 0;
    std::int32_t velocity = 0; ///< 0 to max_velocity.
    NoteId note = 0;           ///< A module ignores events for notes it no longer plays.
    std::int32_t key = 0;      ///< Zero-based note without the module's tuning.
    /// The controller change before scaling, which is finer than `value`. Negative if unknown.
    std::int32_t automation = -1;
    /// For note_on: which notes follow each other. The pattern slot, or the supertrack, is in the
    /// upper half and the track in the lower one. Notes from elsewhere have a slot of live_lane and
    /// their key.
    std::uint64_t lane = 0;

    bool operator==(const Event&) const = default;
};

/// Where in its cycle a waveform goes on after a sample_offset or relative_offset, for modules
/// without a sample. Of 32768, which is a whole cycle.
[[nodiscard]] constexpr std::uint32_t phase_of(const Event& event) noexcept {
    return static_cast<std::uint32_t>(event.value) % 32768U;
}

inline constexpr std::uint64_t live_lane = std::uint64_t{0xFFFFFFFF} << 32U;

/// Takes the events that a module sends to others. They arrive in the same block, after those that
/// come from patterns at the same frame.
class EventOutput {
public:
    static constexpr std::uint32_t all_ports = 0xFFFFFFFF;

    /// Each link from the module has a port. There can be gaps between their numbers. Links that
    /// lead to a single controller don't count here, because notes can't take them.
    [[nodiscard]] virtual std::size_t port_count() const noexcept = 0;
    /// The number of a port, in ascending order. `index` is below port_count().
    [[nodiscard]] virtual std::uint32_t port(std::size_t index) const noexcept = 0;

    /// Whether the link of this port leads to a single controller. That one then takes the place of
    /// the number that automate() and set_hertz() get.
    [[nodiscard]] virtual bool has_controller(std::uint32_t /*port*/) const noexcept {
        return false;
    }

    /// Offsets are at most the block's length. A note's ID only has to be unique in the module:
    /// the receiver gets another one. Not for controllers.
    virtual void send(std::uint32_t port, const Event& event) noexcept = 0;
    /// Changes a controller by its SunVox number, as patterns do. `value` is from 0 to
    /// automation_max.
    virtual void automate(std::uint32_t port, std::uint8_t controller, std::int32_t value,
                          std::uint32_t offset) noexcept = 0;
    /// Gives a controller this frequency as its value, whatever its range is. `lowest` and
    /// `highest`, from 0 to automation_max, are what the ends of that range become.
    virtual void set_hertz(std::uint32_t port, std::uint8_t controller, std::int32_t hertz,
                           std::int32_t lowest, std::int32_t highest,
                           std::uint32_t offset) noexcept = 0;

protected:
    ~EventOutput() = default;
};

/// How a module records sound.
struct SoundFormat {
    std::uint32_t sample_rate = 44100;
    std::uint32_t channels = 2; ///< 1 or 2.
    bool as_16_bits = false;    ///< To be stored like that. It arrives in full.

    bool operator==(const SoundFormat&) const = default;
};

/// Takes the sound that a module records. It arrives in the song later, off the audio thread.
class SoundOutput {
public:
    /// Ends what was recorded before.
    virtual void begin(const SoundFormat& format) noexcept = 0;
    /// Every frame, or every second one if `stride` is 2, and so on. `right` is null in mono.
    virtual void add(const float* left, const float* right, std::uint32_t frames,
                     std::uint32_t stride) noexcept = 0;
    virtual void end() noexcept = 0;

protected:
    ~SoundOutput() = default;
};

/// White noise shared by all modules of an engine, made from the engine's seed.
using NoiseTable = std::array<std::int8_t, 32768>;

/// A numbered block of data that belongs to a module, such as a sample, as SunVox files store it.
struct DataBlock {
    std::uint32_t index = 0;
    std::span<const std::byte> bytes;
};

class Module;

/// Creates the module for a SunVox type name, or null.
using ModuleFactory = std::unique_ptr<Module> (*)(std::string_view type);

struct PrepareInfo {
    std::uint32_t sample_rate = 44100;
    std::uint32_t max_frames = 0;
    /// Length of the ramp that hides steps in volume and similar values. 0 turns it off.
    std::uint32_t smoothing_frames = 0;
    std::shared_ptr<const NoiseTable> noise;
    std::uint64_t seed = 0;  ///< For random numbers. Every module of a song gets another one.
    std::uint32_t songs = 1; ///< How many songs are around the module.
    /// It is, or is in a song in, the effect inside another module. Such modules have no effects
    /// of their own: each has a copy for every voice, so that they would multiply.
    bool inside_effect = false;
    /// For the modules inside a module. If it is null, only those of the registry are available.
    ModuleFactory create = nullptr;
};

/// Musical time, for modules that follow the tempo.
struct Timing {
    std::uint32_t tick_length = 256 * 918; ///< In 1/256 frames.
    std::uint32_t ticks_per_line = 6;
    bool playing = false; ///< Whether the song plays, or only what is played live.
};

/// The channels of one input, or nulls.
using InputLink = std::array<const float*, max_channels>;

/// How many links a module can tell apart.
inline constexpr std::size_t max_input_links = 32;

struct ProcessArgs {
    std::uint32_t frames = 0; ///< May be zero, to deliver events only.
    Timing timing{};          ///< For the whole block.
    /// Always valid for the descriptor's channel counts. Inputs hold zeros if nothing arrives.
    std::array<const float*, max_channels> inputs{};
    std::array<float*, max_channels> outputs{};
    /// Sorted by offset. Offsets are at most `frames`.
    std::span<const Event> events;
    /// Null if nobody listens.
    EventOutput* event_output = nullptr;
    /// For modules with Descriptor::separate_inputs: what arrives over each link, by its place
    /// among the module's links. `inputs` holds the sum. Nulls where there is no link.
    std::span<const InputLink> links{};
    /// Sound from outside the song, such as a microphone. Nulls if there is none.
    InputLink outside{};
    /// Null if nobody wants recordings, as when a song is exported.
    SoundOutput* sound_output = nullptr;
};

class Module {
public:
    Module() = default;
    Module(const Module&) = delete;
    Module& operator=(const Module&) = delete;
    virtual ~Module() = default;

    [[nodiscard]] virtual const Descriptor& descriptor() const noexcept = 0;

    /// May differ between instances, but only load_data() changes them.
    [[nodiscard]] virtual std::span<const ControllerInfo> controllers() const noexcept = 0;
    /// The same list, for longer than the module lives. Null if every instance has the same one.
    [[nodiscard]] virtual std::shared_ptr<const ControllerList> shared_controllers() const {
        return nullptr;
    }
    [[nodiscard]] virtual std::int32_t controller(std::size_t index) const noexcept = 0;
    /// Sets a starting value, clamped to the range. During playback, send an event instead.
    virtual void set_controller(std::size_t index, std::int32_t value) noexcept = 0;

    /// Takes over the module's data, which may be damaged, and adds a sentence to `issues` for
    /// everything that it can't use. Options in it arrive by set_controller() instead. Called off
    /// the audio thread, before prepare().
    virtual void load_data(std::span<const DataBlock> /*blocks*/,
                           std::vector<std::string>& /*issues*/) {}

    /// Called off the audio thread before process(). Only this and load_data() may allocate.
    virtual void prepare(const PrepareInfo& info) = 0;
    /// Forgets all sound and starts from the controllers as they are now, as prepare() does, but
    /// may be called on the audio thread. Settings that move slowly have arrived. False if the
    /// module can't do that.
    [[nodiscard]] virtual bool begin_again() noexcept { return false; }
    /// Sentences about what the last prepare() couldn't do.
    [[nodiscard]] virtual std::vector<std::string> issues() const { return {}; }

    /// Returns the number of channels written: 0 means silence, with the outputs left undefined,
    /// and 1 means that the first channel stands for both.
    [[nodiscard]] virtual unsigned process(const ProcessArgs& args) noexcept = 0;
};

} // namespace tracker::modules
