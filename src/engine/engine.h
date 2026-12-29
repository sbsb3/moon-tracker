#pragma once

#include "core/project.h"
#include "engine/graph.h"
#include "engine/metronome.h"
#include "engine/module_midi.h"
#include "engine/performance.h"
#include "engine/sequencer.h"
#include "engine/signals.h"
#include "engine/sound_recorder.h"
#include "modules/dsp.h"
#include "modules/module.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace tracker::engine {

struct EngineConfig {
    static constexpr std::uint32_t min_sample_rate = 8000;
    static constexpr std::uint32_t max_sample_rate = 192000;

    std::uint32_t sample_rate = 44100; ///< Clamped to the limits above.
    bool loop = false;                 ///< Start again after the last line.
    /// Ramp over steps in volume. SunVox 1.3b doesn't, so comparisons with it turn this off.
    bool smoothing = true;
    std::uint32_t seed = 0;
    bool metering = false; ///< Measure how long each module takes, and allow watching them.
    std::shared_ptr<const modules::NoiseTable> noise{}; ///< Made from the seed if null.
    std::uint32_t songs = 1;    ///< 1 plus how many songs this one is inside of.
    bool inside_effect = false; ///< See modules::PrepareInfo.
};

/// Time spent in modules since the engine or its latest update was made. The audio thread adds to
/// it; any thread may read it.
struct Meters {
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);

    explicit Meters(std::size_t module_slots) : nanoseconds(module_slots) {}

    std::vector<std::atomic<std::uint64_t>> nanoseconds; ///< By module slot.
    std::atomic<std::uint64_t> frames{0};                ///< Rendered in that time.
};

/// Plays one project. Engines are independent of each other.
///
/// Two threads can share an engine: the audio thread calls the functions marked noexcept, and a
/// control thread the others. `Player` connects them. issues() and meters() belong to the control
/// thread too.
class Engine final : private SequencerSink {
    struct Song;

public:
    /// A prepared edit. After it was applied, it holds what the edit replaced, and should be
    /// destroyed outside the audio thread.
    class Update {
    public:
        Update(const Update&) = delete;
        Update& operator=(const Update&) = delete;
        ~Update();

    private:
        friend class Engine;
        explicit Update(std::unique_ptr<Song> song);
        std::unique_ptr<Song> song_;
    };

    /// Prepares everything. The project must not change afterwards.
    Engine(std::shared_ptr<const core::Project> project, const EngineConfig& config);

    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    /// Prepares the change to another version of the project. Modules whose slot, type and data
    /// are the same go on sounding, unless a controller changed that needs prepare(), and only
    /// controllers that differ between the versions change. Every update must be applied, in the
    /// order in which they were prepared.
    [[nodiscard]] std::unique_ptr<Update>
    prepare_update(std::shared_ptr<const core::Project> project);
    void apply(Update& update) noexcept;

    /// Plays from a line. Notes that still sound are cut. Controllers keep the values that an
    /// earlier run has set, as in SunVox.
    void start(std::int64_t line = 0) noexcept;
    /// The same with a single pattern, which then repeats; see Sequencer::start_pattern().
    void start_pattern(std::size_t slot) noexcept;
    void set_next_pattern(std::size_t slot) noexcept;
    /// Stops the song and releases its notes.
    void stop() noexcept;
    /// Every module releases its notes.
    void end_all_notes() noexcept;
    /// Ends all sound at once.
    void silence() noexcept;
    void set_loop(bool loop) noexcept;

    /// Plays a note outside the patterns. The caller picks the ID, with `live_note` set. `key` is
    /// zero-based, and `bend` in 1/256 semitones.
    void note_on(std::size_t module, std::uint8_t key, std::int32_t velocity, std::int32_t bend,
                 modules::NoteId note) noexcept;
    void bend_note(std::size_t module, std::uint8_t key, std::int32_t bend,
                   modules::NoteId note) noexcept;
    void change_velocity(std::size_t module, std::int32_t velocity, modules::NoteId note) noexcept;
    void note_off(std::size_t module, modules::NoteId note) noexcept;
    /// Overrides the tempo from the next tick on, whatever the song says. The length is in 1/256
    /// frames. Null ends that. Updates keep it.
    void set_tick_length(std::optional<std::uint32_t> length) noexcept;
    /// Ticks that were played since the last start, also a part of one.
    [[nodiscard]] double ticks_since_start() const noexcept;
    /// Changes a controller by its SunVox number, as automation does: 0 to 0x8000 covers the range
    /// of most controllers.
    void automate(std::size_t module, std::uint8_t controller, std::uint16_t value) noexcept;

    /// Reports the notes and controller changes above while the song plays. Null ends that.
    void set_performance(Performance* performance) noexcept { performance_ = performance; }
    /// Takes what the modules of this song record. Null ends that.
    void set_sound_recorder(SoundRecorder* recorder) noexcept { sound_recorder_ = recorder; }
    /// Takes the messages for MIDI devices. Only for a song that isn't inside a module. Null ends
    /// that.
    void set_midi_sender(MidiSender* sender) noexcept { midi_.set_sender(sender); }
    /// Where the next frame is in the song.
    [[nodiscard]] SongPosition position() const noexcept;
    /// See Metronome::set(). The clicks aren't part of the song, nor of its volume.
    void set_metronome(std::uint32_t beat, std::uint32_t bar) noexcept {
        metronome_.set(beat, bar);
    }

    static constexpr modules::NoteId live_note = modules::NoteId{1} << 63U;

    // Mostly for a song that plays inside a module. Updates don't keep these settings.

    /// What surrounds the song during a block. The sound has to cover the rest of it.
    struct Surroundings {
        std::array<const float*, modules::max_channels> inputs{}; ///< Sound for the input module.
        /// Gets what is sent to the output, if it isn't null.
        modules::EventOutput* events = nullptr;
        /// Sound from a device, for every module of type Input. Songs inside modules don't get it.
        std::array<const float*, modules::max_channels> outside{};
    };

    /// render() goes on from `offset`, which is in the block.
    void surround(const Surroundings& surroundings, std::uint32_t offset) noexcept {
        surroundings_ = surroundings;
        offset_ = offset;
    }
    /// The module that gets sound and new notes from outside. Those that sound stay where they are.
    void set_input_module(std::size_t module) noexcept { input_module_ = module; }
    /// Passes an event for a note to the input module. A note from outside and one of the patterns
    /// that have the same lane and module replace each other, as on a track.
    void receive(const modules::Event& event) noexcept;
    /// Changes a controller by its SunVox number. `value` is in the controller's own range.
    void control(std::size_t module, std::uint8_t controller, std::int32_t value,
                 std::int32_t automation) noexcept;
    /// Moves there smoothly, or jumps if nothing can sound yet.
    void set_volume(std::int32_t volume, bool at_once) noexcept;
    /// Starts again like start(), but only releases the notes and keeps the tempo.
    void restart(std::int64_t line = 0) noexcept;
    /// Goes on with another line at once.
    void jump_now(std::int64_t line) noexcept;
    /// Changes the tempo now, also for the rest of the current tick.
    void set_bpm(std::int32_t bpm) noexcept;
    /// Takes the tempo from outside whenever it changes there. In between, the song can change its
    /// own.
    void follow(const modules::Timing& timing) noexcept;
    /// The next follow() takes the tempo in any case.
    void follow_again() noexcept { outer_timing_.reset(); }
    /// Moves the notes of the patterns up, in 1/256 semitones.
    void set_transposition(std::int32_t transposition) noexcept { transposition_ = transposition; }
    /// Scales the velocities that patterns send from now on. max_velocity leaves them alone.
    void set_velocity_scale(std::int32_t scale) noexcept { velocity_scale_ = scale; }
    [[nodiscard]] Sequencer& sequencer() noexcept;

    /// The sound of a single module that is linked to the output.
    struct Stem {
        std::size_t module = 0; ///< Slot. Silent if nothing of it reaches the output.
        std::span<float> left;  ///< Both have the size of the whole block.
        std::span<float> right;
    };

    /// Turns signals() on or off. It needs `metering`.
    void watch(bool on) noexcept { watching_ = on && metering_; }

    /// Renders both channels, which must be the same size. Any size works and gives the same
    /// result. Safe on an audio thread: no allocation, locks or exceptions.
    ///
    /// Each of `stems` gets the sound that one module adds to the song, with the song's volume.
    void render(std::span<float> left, std::span<float> right,
                std::span<const Stem> stems = {}) noexcept;

    /// False before start() and after the last line. Released notes may still sound then.
    [[nodiscard]] bool playing() const noexcept { return sequencer().playing(); }
    [[nodiscard]] const Sequencer& sequencer() const noexcept;
    [[nodiscard]] std::uint32_t sample_rate() const noexcept { return sample_rate_; }
    /// Length of the song without the sound that follows its last line. Slow.
    [[nodiscard]] SongLength song_length() const { return sequencer().song_length(sample_rate_); }
    [[nodiscard]] std::uint64_t song_frames() const { return song_length().frames; }
    /// Reasons why the newest version of the song won't sound as intended. Module names are quoted
    /// as they are.
    [[nodiscard]] const std::vector<std::string>& issues() const noexcept { return issues_; }

    /// Of the newest version.
    [[nodiscard]] std::shared_ptr<const Meters> meters() const noexcept { return meters_; }
    /// What the modules sound like while they are watched. Most updates keep it. Null without
    /// `metering`. For the control thread.
    [[nodiscard]] Signals* signals() const noexcept { return signals_.get(); }

private:
    static constexpr std::uint32_t max_chunk = 256;
    /// Sound takes 20 ms between two Feedback modules, as in SunVox.
    static constexpr std::uint32_t delays_per_second = 50;
    static constexpr std::size_t max_events = 4096;
    static constexpr std::size_t max_sent_events = 8192;
    /// Many small songs can be inside one, and each needs these buffers.
    static constexpr std::size_t inner_song_divisor = 8;
    static constexpr std::uint32_t not_rendered = 0xFFFFFFFF;
    static constexpr std::uint32_t no_event = 0xFFFFFFFF;

    using Channel = std::array<float, max_chunk>;
    using Stereo = std::array<Channel, modules::max_channels>;

    struct Node {
        std::unique_ptr<modules::Module> module;     ///< Null for the output and unknown types.
        std::array<std::uint8_t, 256> controllers{}; ///< Index plus one by SunVox number.
        Stereo output{};
        unsigned channels = 0;     ///< Valid channels in `output`; 0 is silence.
        modules::SmoothValue gain; ///< Goes to zero when muted.
        modules::SmoothValue dry;  ///< Share of the input in the output; all of it if bypassed.
        /// The latest sound of a node whose plan says `delayed`, both channels one after the other.
        /// All of these are in step; see `history_position_`.
        std::vector<float> history;
        bool synth = false;
        bool muted = false;
        bool bypassed = false;
        bool continues = false; ///< The module comes from the version before.
        bool sends_events = false;
        bool sends_notes = false;
        bool has_sound = false; ///< Of its own, or that it passes on.
        bool solo = false;      ///< Or it is played by a module that is.
        std::size_t event_count = 0;
        std::size_t first_event = 0;
        /// Events from other modules in this block, as a list in `sent_`.
        std::uint32_t first_sent = no_event;
        std::uint32_t last_sent = no_event;
        std::uint32_t take = 0; ///< What the module records now, or 0. See SoundRecorder.
    };

    struct QueuedEvent {
        std::uint32_t node = 0;
        modules::Event event;
    };

    /// An event that one module sent to another.
    struct SentEvent {
        modules::Event event;
        std::uint32_t next = no_event;
    };

    /// Passes on what a module sends while it runs.
    class Output;
    /// Passes on what a module records.
    class Recording;

    /// A link through which a module sends notes.
    struct NoteLink {
        std::uint32_t from = 0; ///< Module slot.
        std::uint32_t port = 0;
        std::uint32_t to = 0;

        auto operator<=>(const NoteLink&) const = default;
    };

    struct ControllerChange {
        std::uint32_t node = 0;
        std::uint16_t controller = 0; ///< Index.
        std::int32_t value = 0;
    };

    /// Everything that belongs to one version of the project.
    struct Song {
        Song(std::shared_ptr<const core::Project> source, std::uint32_t seed);

        /// Decides from `flags` which nodes are heard.
        void update_flags() noexcept;

        std::shared_ptr<const core::Project> project;
        Sequencer sequencer;
        RenderPlan plan;
        std::vector<Node> nodes;
        std::vector<std::uint32_t> node_of_module;
        std::vector<std::uint32_t> flags; ///< Of the modules, by slot. Effects can change them.
        std::vector<ModuleMidi::Settings> midi; ///< Of the modules, by slot.
        std::vector<ControllerChange> changes;  ///< Since the version before.
        std::vector<NoteLink> note_links;       ///< Sorted.
        /// Nodes that no longer get events from a module that may have started notes there.
        std::vector<std::uint32_t> cut_off;
        std::int32_t volume = 0;
        std::shared_ptr<Meters> meters;
        std::shared_ptr<Signals> signals; ///< Shared between versions, or null.
    };

    /// A note from outside.
    struct ReceivedNote {
        modules::NoteId outside = 0;
        modules::NoteId inside = 0;
        std::uint64_t lane = 0;
        std::size_t module = 0;
        bool replaced = false; ///< By one of a pattern, which ends with this one.
    };

    /// The tempo around the song, as follow() saw it last.
    struct OuterTiming {
        std::uint32_t tick_length = 0;
        std::uint32_t ticks_per_line = 0;
        std::int32_t bpm = 0; ///< Rounded.
    };

    /// What the control thread remembers about a module slot of the newest version.
    struct Slot {
        bool available = false; ///< A module exists for it.
        /// Only if they depend on its data.
        std::shared_ptr<const modules::ControllerList> controllers;
        std::vector<std::string> data_issues;
    };

    [[nodiscard]] std::unique_ptr<Song> prepare(std::shared_ptr<const core::Project> project);
    void prepare_module(Song& song, std::uint32_t node, const core::Module& source,
                        const core::Module* earlier, Slot& slot);
    void find_note_links(Song& song) const;
    void report(std::string issue);
    static void set_gain(Node& node, std::uint32_t ramp) noexcept;

    void send(std::size_t module, const modules::Event& event) noexcept override;
    void send_to_all(const modules::Event& event) noexcept override;
    void automate(std::size_t module, std::uint8_t controller, std::uint16_t value, bool voice,
                  modules::NoteId note) noexcept override;
    void change_flags(std::size_t module, std::uint32_t set, std::uint32_t reset) noexcept override;
    void bind_midi(std::size_t module, std::uint8_t message,
                   std::uint8_t controller) noexcept override;
    /// Passes an event for a node on to the module's MIDI device, if it has one.
    void send_midi(std::uint32_t node, const modules::Event& event) noexcept;
    /// The same for a controller. Only for numbers that the module itself doesn't have.
    void send_midi_control(std::uint32_t node, std::uint8_t controller, std::int32_t value,
                           std::uint32_t offset) noexcept;
    /// The event for a change of a controller. Nothing if the module doesn't have it.
    [[nodiscard]] std::optional<modules::Event> controller_event(std::uint32_t node,
                                                                 std::uint8_t controller,
                                                                 std::int32_t value) const noexcept;
    /// Automation that sets a controller to a value in the range that it has now.
    [[nodiscard]] std::int32_t automation_for(std::uint32_t node, std::uint8_t controller,
                                              std::int32_t value) const noexcept;
    void queue(std::uint32_t node, const modules::Event& event) noexcept;
    [[nodiscard]] std::uint32_t current_tick_length() const noexcept;
    /// After a change of the tempo within a tick.
    void change_tick_length() noexcept;
    /// A note of a pattern begins and replaces those from outside on its lane.
    void replace_received(const modules::Event& event, std::size_t module) noexcept;
    void report_performed(Performed performed) noexcept;
    /// Adds an event from another module, for the block that is being rendered.
    void pass_on(std::uint32_t node, const modules::Event& event) noexcept;
    /// All events for a node in this block, sorted by offset.
    [[nodiscard]] std::span<const modules::Event> collect_events(Node& node) noexcept;

    /// Hands the queued events to the modules and renders. With no frames, only the events.
    void process(std::uint32_t frames) noexcept;
    /// Adds the modules' last block to the signals, and the final sound for the output.
    void record_signals(const float* left, const float* right, std::uint32_t frames) noexcept;
    /// Writes what a module has just made, times the volume of each frame.
    void render_stem(const Stem& stem, std::size_t start,
                     std::span<const float> volumes) const noexcept;
    /// Replaces the output by the input, which is in `mix_`, if the node is bypassed.
    void apply_bypass(Node& node, std::uint32_t frames) noexcept;
    void apply_gain(Node& node, std::uint32_t frames) noexcept;
    /// Keeps what a module has just made for the nodes that get it later.
    void record_history(Node& node, std::uint32_t frames) noexcept;
    /// Sets `mix_` to the sound that a node made a while ago, or to silence.
    void mix_history(std::uint32_t source, std::uint32_t frames) noexcept;
    /// Sets `mix_` to the sum of a node's inputs.
    void mix_inputs(std::size_t node, std::uint32_t frames) noexcept;
    /// Sets `links_` to the inputs of a node one by one, as far as they are used.
    [[nodiscard]] std::span<const modules::InputLink> separate_inputs(std::size_t node) noexcept;

    // For the control thread.
    modules::PrepareInfo info_;
    std::uint32_t seed_;
    std::shared_ptr<const core::Project> newest_project_;
    std::vector<Slot> newest_slots_;
    std::vector<NoteLink> newest_note_links_;
    std::shared_ptr<const Meters> meters_;
    std::shared_ptr<Signals> signals_;
    std::vector<std::string> issues_;

    // For the audio thread. The settings never change.
    std::uint32_t sample_rate_;
    std::uint32_t ramp_;
    std::uint32_t delay_;     ///< Of sound between Feedback modules, in frames.
    std::uint32_t max_block_; ///< Not longer than the delay, so that nodes can run in any order.
    std::uint32_t history_size_;
    std::uint32_t history_position_ = 0; ///< Where the next frame goes.
    bool metering_;
    bool watching_ = false;
    std::size_t max_queued_;
    std::size_t max_sent_;
    std::unique_ptr<Song> song_;
    std::vector<QueuedEvent> queue_;
    std::vector<modules::Event> sorted_events_; ///< The queue, grouped by node.
    std::vector<SentEvent> sent_;
    std::vector<std::uint32_t> sent_order_;  ///< Scratch space for collect_events().
    std::vector<modules::Event> all_events_; ///< The result of collect_events().
    Stereo mix_{};
    std::array<modules::InputLink, modules::max_input_links> links_{};
    Channel silence_{}; ///< Stays so.
    modules::SmoothValue volume_;
    std::uint32_t tick_length_;
    std::uint32_t position_ = 0; ///< Within the tick, in 1/256 frames.
    std::int64_t ticks_ = 0;     ///< That have begun since the start.
    bool flags_changed_ = false; ///< By an effect, since the last process().
    Surroundings surroundings_;
    std::uint32_t offset_ = 0; ///< Of the next frame in the block of the module around the song.
    std::size_t input_module_ = 0; ///< 0 for none.
    std::int32_t transposition_ = 0;
    std::int32_t velocity_scale_ = modules::max_velocity;
    static constexpr std::size_t max_received_notes = 128;
    std::array<ReceivedNote, max_received_notes> received_{}; ///< The oldest one first.
    std::size_t received_count_ = 0;
    std::optional<OuterTiming> outer_timing_;
    bool starting_ = false; ///< The first tick is due, whatever its length.
    std::optional<std::uint32_t> outer_tick_length_;
    Performance* performance_ = nullptr;
    SoundRecorder* sound_recorder_ = nullptr;
    ModuleMidi midi_;
    Metronome metronome_;
};

} // namespace tracker::engine
