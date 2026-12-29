#pragma once

#include "engine/engine.h"
#include "engine/midi_player.h"
#include "engine/midi_sender.h"
#include "engine/midi_sync.h"
#include "engine/sound_recorder.h"
#include "engine/spsc_queue.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace tracker::engine {

/// Plays a project in real time while it is edited.
///
/// Three threads can use it at once: a control thread, one that delivers MIDI messages, and the
/// audio thread, which never waits for the others. Everything is for the control thread unless
/// noted. Changes take effect at the start of the next block.
class Player {
public:
    struct Status {
        bool playing = false;
        std::int64_t line = 0;
        std::int32_t bpm = 0; ///< Of the clock, if the song follows one.
        bool follows_clock = false;
        std::int32_t ticks_per_line = 0;
        std::optional<std::size_t> pattern{}; ///< The slot of the one that plays alone.
    };

    /// Shares of the time that the sound lasts: at 1, the processor can't keep up.
    struct Load {
        float average = 0.0F;
        float peak = 0.0F;            ///< Of the slowest block.
        std::uint64_t overruns = 0;   ///< Blocks that took longer than they last, since the start.
        std::vector<float> modules{}; ///< Averages by module slot.
    };

    /// The highest absolute values of the sound.
    struct Peaks {
        float left = 0.0F;
        float right = 0.0F;
    };

    Player(std::shared_ptr<const core::Project> project, EngineConfig config);
    /// The audio and MIDI threads must have stopped.
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    /// Replaces the project with an edited version. Playback goes on; see
    /// Engine::prepare_update(). If the audio thread is behind, only the newest version is kept,
    /// and poll() sends it later.
    void set_project(std::shared_ptr<const core::Project> project);
    /// Replaces the MIDI map in the same way. Held notes go on.
    void set_midi_map(MidiMap map);
    /// Sends what is waiting and frees what the audio thread no longer uses. Call it regularly.
    void poll();
    /// True if the audio thread has taken over all edits, as of the last poll().
    [[nodiscard]] bool settled() const noexcept;

    // These return false if the queue is full, which means that no audio is running.
    bool play(std::int64_t line = 0) noexcept;
    /// Repeats one pattern; see Sequencer::start_pattern().
    bool play_pattern(std::size_t slot) noexcept;
    /// Lets another one follow. Does nothing if the song plays instead.
    bool set_next_pattern(std::size_t slot) noexcept;
    bool stop() noexcept;
    bool silence() noexcept;
    bool set_loop(bool loop) noexcept;
    /// Velocity is 0 to 256, and `bend` in 1/256 semitones above the key. Returns the note's ID, or
    /// 0 if it failed.
    modules::NoteId note_on(std::uint32_t module, std::uint8_t key, std::int32_t velocity,
                            std::int32_t bend = 0) noexcept;
    /// Changes a note that sounds. `key` is the one it began with.
    bool bend_note(std::uint32_t module, std::uint8_t key, std::int32_t bend,
                   modules::NoteId note) noexcept;
    bool change_velocity(std::uint32_t module, std::int32_t velocity,
                         modules::NoteId note) noexcept;
    bool note_off(std::uint32_t module, modules::NoteId note) noexcept;
    /// See Engine::automate(). Doesn't change the project.
    bool automate(std::uint32_t module, std::uint8_t controller, std::uint16_t value) noexcept;
    /// From now on, notes and controller changes from here and from MIDI are reported with their
    /// place in the song, and the song goes on after its end; see Sequencer::set_endless(). `take`
    /// tells recordings apart. 0 ends it.
    bool record(std::uint32_t take) noexcept;
    /// What was played while recording, in order. False if there is nothing more.
    [[nodiscard]] bool next_performed(Performed& performed) noexcept {
        return performance_.pop(performed);
    }
    /// How much of it was lost since the last call, because nobody fetched it in time.
    [[nodiscard]] std::uint32_t take_lost() noexcept { return performance_.take_lost(); }
    /// What modules record, such as a Sampler: see SoundRecorder::pop().
    [[nodiscard]] bool next_sound(SoundRecorder::Piece& piece, std::vector<float>& sound) {
        return sound_recorder_.pop(piece, sound);
    }
    /// Frames of it that were lost since the last call, because nobody fetched it in time.
    [[nodiscard]] std::uint32_t take_lost_sound() noexcept { return sound_recorder_.take_lost(); }
    /// See Metronome::set().
    bool set_metronome(std::uint32_t beat, std::uint32_t bar) noexcept;

    [[nodiscard]] Status status() const noexcept;
    /// Covers the time since the last call, or since the last edit for the modules.
    [[nodiscard]] Load load();
    /// The same for the output, since the last call.
    [[nodiscard]] Peaks take_peaks() noexcept;
    /// Whether the audio thread keeps what single modules sound like. It costs time, so turn it off
    /// while nobody looks.
    void watch_modules(bool on) noexcept { watching_.store(on, std::memory_order_relaxed); }
    /// The highest absolute value of a module's sound since the last call. Slot 0 is the output.
    [[nodiscard]] float take_module_peak(std::size_t module) noexcept;
    /// The latest sound of a module; see Signals::read().
    void read_wave(std::size_t module, Signals::Wave& wave) const noexcept;
    void read_sound(std::size_t module, Signals::Sound& sound) const noexcept;
    void read_side(std::size_t module, Signals::Sound& side) const noexcept;
    [[nodiscard]] const std::vector<std::string>& issues() const noexcept {
        return engine_.issues();
    }

    /// For the MIDI thread. False if the message was lost because the queue is full.
    bool send_midi(const MidiMessage& message) noexcept { return midi_.push(message); }

    /// For the thread that sends MIDI messages to devices: the next one, or false. They come almost
    /// in the order of their time.
    [[nodiscard]] bool next_midi(OutgoingMidi& message) noexcept {
        return midi_sender_->pop(message);
    }

    /// For the audio thread. Both channels must be the same size.
    void render(std::span<float> left, std::span<float> right) noexcept {
        render(left, right, now());
    }
    /// The same with another time, for tests of MIDI.
    void render(std::span<float> left, std::span<float> right, std::int64_t time) noexcept;
    /// Lets the Input modules hear this sound during the next render(), which must not be longer.
    /// Later ones are silent again.
    void hear(std::span<const float> left, std::span<const float> right) noexcept;

    /// The time for MidiMessage, in nanoseconds.
    [[nodiscard]] static std::int64_t now() noexcept;

private:
    static_assert(std::atomic<std::int64_t>::is_always_lock_free);
    static_assert(std::atomic<float>::is_always_lock_free);

    static constexpr std::size_t max_commands = 1024;
    static constexpr std::size_t max_in_flight = 4; ///< Updates and maps with the audio thread.
    /// Notes started here have this bit too, so that they differ from those of MIDI.
    static constexpr modules::NoteId control_note = modules::NoteId{1} << 62U;

    enum class CommandType : std::uint8_t {
        play,
        play_pattern,
        set_next_pattern,
        stop,
        silence,
        set_loop,
        note_on,
        bend_note,
        change_velocity,
        note_off,
        automate,
        record,
        set_metronome,
        update,
        set_map,
    };

    struct Command {
        CommandType type = CommandType::stop;
        std::uint8_t number = 0; ///< Key or controller.
        std::uint32_t module = 0;
        std::int32_t bend = 0;
        std::int64_t value = 0;
        modules::NoteId note = 0;
        Engine::Update* update = nullptr; ///< Owned by the command.
        const MidiMap* map = nullptr;     ///< The same.
    };

    /// What the audio thread hands back, to be freed.
    struct Used {
        Engine::Update* update = nullptr;
        const MidiMap* map = nullptr;
    };

    void execute(const Command& command) noexcept;
    void collect() noexcept;
    [[nodiscard]] bool can_send_edit() const noexcept;

    Engine engine_;

    SpscQueue<Command, max_commands> commands_;
    SpscQueue<MidiMessage, max_commands> midi_;
    SpscQueue<Used, max_in_flight * 2> used_; ///< Never full.

    // For the control thread.
    std::shared_ptr<const core::Project> waiting_project_;
    std::unique_ptr<const MidiMap> waiting_map_;
    std::size_t in_flight_ = 0;
    modules::NoteId last_note_ = 0;
    std::shared_ptr<const Meters> load_meters_;
    std::vector<std::uint64_t> load_nanoseconds_;
    std::uint64_t load_frames_ = 0;
    std::uint64_t load_busy_ = 0;
    std::uint64_t load_rendered_ = 0;

    // For the audio thread.
    MidiPlayer midi_player_;
    MidiSync midi_sync_;
    const MidiMap* map_ = nullptr; ///< Owned.
    bool recording_ = false;
    std::span<const float> heard_left_;
    std::span<const float> heard_right_;

    Performance performance_;      ///< From the audio thread to the control thread.
    SoundRecorder sound_recorder_; ///< The same.
    /// From the audio thread to the one that sends. Large, so not in here.
    std::unique_ptr<MidiSender> midi_sender_ = std::make_unique<MidiSender>();

    std::atomic<bool> watching_{false}; ///< From the control thread to the audio thread.

    // From the audio thread to the control thread.
    std::atomic<bool> playing_{false};
    std::atomic<std::int64_t> line_{0};
    std::atomic<std::int64_t> pattern_{-1}; ///< The one that plays alone, or -1.
    std::atomic<std::int32_t> bpm_{0};
    std::atomic<bool> follows_clock_{false};
    std::atomic<std::int32_t> ticks_per_line_{0};
    std::atomic<std::uint64_t> busy_{0}; ///< Nanoseconds.
    std::atomic<std::uint64_t> rendered_{0};
    std::atomic<float> peak_{0.0F};
    std::atomic<std::uint64_t> overruns_{0};
    std::atomic<float> left_peak_{0.0F};
    std::atomic<float> right_peak_{0.0F};
};

} // namespace tracker::engine
