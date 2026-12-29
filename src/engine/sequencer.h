#pragma once

#include "core/project.h"
#include "engine/live_patterns.h"
#include "modules/module.h"
#include "modules/random.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace tracker::engine {

/// Length of a tick in frames, with 8 fractional bits. At least one frame.
[[nodiscard]] std::uint32_t tick_length(std::uint32_t sample_rate, std::int32_t bpm) noexcept;

/// Receives what the sequencer plays.
class SequencerSink {
public:
    virtual void send(std::size_t module, const modules::Event& event) noexcept = 0;
    virtual void send_to_all(const modules::Event& event) noexcept = 0;
    /// An automation value for a controller, by its SunVox number. `voice` is set if the change
    /// belongs to one note, which is 0 if nothing plays there.
    virtual void automate(std::size_t module, std::uint8_t controller, std::uint16_t value,
                          bool voice, modules::NoteId note) noexcept = 0;
    /// Sets, then resets, flags of core::Module: mute, solo and bypass.
    virtual void change_flags(std::size_t module, std::uint32_t set,
                              std::uint32_t reset) noexcept = 0;
    /// Effect 35: sends another MIDI message in place of a controller; see ModuleMidi.
    virtual void bind_midi(std::size_t /*module*/, std::uint8_t /*message*/,
                           std::uint8_t /*controller*/) noexcept {}

protected:
    ~SequencerSink() = default;
};

struct SongLength {
    std::uint64_t frames = 0;
    bool repeats = false; ///< It jumps back for ever. `frames` ends where it starts to repeat.
};

/// Plays the patterns of a project tick by tick. It knows nothing about audio.
///
/// Usually every pattern slot has tracks of its own. With supertracks, all patterns in a row of the
/// timeline share the tracks and their effects; docs/supertracks.md has the details.
class Sequencer {
public:
    /// Limits on hostile songs. Patterns beyond them don't play.
    static constexpr std::size_t max_playing_patterns = 256;
    static constexpr std::size_t max_total_tracks = std::size_t{1} << 20U;

    /// Delays are counted in parts of a tick.
    static constexpr std::uint32_t tick_parts = 32;

    /// Allocates; tick() doesn't. The seed is for effects that choose at random.
    explicit Sequencer(std::shared_ptr<const core::Project> project, std::uint32_t seed = 0);

    /// Starts playing at a line, with the project's tempo. Does nothing if the song is empty.
    void start(std::int64_t line = 0) noexcept;
    /// Plays the pattern of a slot again and again, and nothing else, even if it is muted. Does
    /// nothing if there is none.
    void start_pattern(std::size_t slot) noexcept;
    /// While a pattern plays alone, chooses the one that follows at its end.
    void set_next_pattern(std::size_t slot) noexcept { next_alone_ = slot; }
    /// The slot of the pattern that plays alone, if one does.
    [[nodiscard]] std::optional<std::size_t> pattern_alone() const noexcept { return alone_; }
    /// Advances by one tick. The first tick after start() plays the first line.
    void tick(SequencerSink& sink) noexcept;
    /// When the next delayed cell is due, from 0 to tick_parts - 1 after the current tick began.
    /// tick_parts if there is none before the next tick.
    [[nodiscard]] std::uint32_t next_delay() const noexcept {
        return playing_ ? next_delay_ : tick_parts;
    }
    /// Plays the cells that are due at next_delay().
    void play_delayed(SequencerSink& sink) noexcept;
    /// Stops at once and releases the notes.
    void stop(SequencerSink& sink) noexcept;
    /// Takes over the position, notes and effects of a sequencer that has been playing an earlier
    /// version of the same project. Notes whose pattern or track is gone are released. Doesn't
    /// allocate.
    void continue_from(Sequencer& earlier, SequencerSink& sink) noexcept;

    void set_loop(bool loop) noexcept { loop_ = loop; }
    /// For recording: the lines go on in order for ever, also after the song and in an empty one.
    /// Until it is turned off, effects can't jump or stop the song.
    void set_endless(bool endless) noexcept { endless_ = endless; }

    // For a song inside a module. An update of the project doesn't keep these settings.

    /// Changes the tempo now and for later starts.
    void change_bpm(std::int32_t bpm) noexcept;
    void change_ticks_per_line(std::int32_t ticks) noexcept;
    /// Starts again from a line, with the tempo that effects have set.
    void restart(std::int64_t line = 0) noexcept;
    /// Goes on with another line at the next tick, in the middle of the current one.
    void jump_now(std::int64_t line) noexcept;
    /// Turns the jump effect off until the next start.
    void ignore_jumps() noexcept { ignores_jumps_ = true; }
    /// Whether patterns can play the output, as if it was a module.
    void set_output_playable(bool playable) noexcept { output_playable_ = playable; }
    /// Whether the end of the song ends the notes of others too, not only those of its patterns.
    void set_ends_other_notes(bool ends) noexcept { ends_other_notes_ = ends; }
    /// Ends the note of a pattern on a lane of modules::Event, if it plays that module.
    void release_lane(std::uint64_t lane, std::size_t module, SequencerSink& sink) noexcept;

    [[nodiscard]] bool playing() const noexcept { return playing_; }
    [[nodiscard]] std::int32_t bpm() const noexcept { return flow_.bpm; }
    [[nodiscard]] std::int32_t ticks_per_line() const noexcept { return flow_.ticks_per_line; }
    /// One less than the first line right after a start there.
    [[nodiscard]] std::int64_t line() const noexcept { return line_; }
    /// The current tick of the line. The last one of the line before right after a start.
    [[nodiscard]] std::int32_t tick_in_line() const noexcept { return tick_; }
    /// Whether effect 34 has asked for MIDI controllers without their lower halves.
    [[nodiscard]] bool short_midi_controllers() const noexcept;
    /// Where the song starts, or the pattern that plays alone, which may lie before the song.
    [[nodiscard]] std::int64_t first_line() const noexcept;
    /// Where the song is after this many lines, if effects don't jump: it goes round if it repeats.
    /// Nothing if it has ended.
    [[nodiscard]] std::optional<std::int64_t> line_after(std::int64_t lines) const noexcept;
    /// With which the song starts.
    [[nodiscard]] std::int32_t first_ticks_per_line() const noexcept { return start_ticks_; }
    [[nodiscard]] std::int64_t song_lines() const noexcept { return song_lines_; }
    /// From which a song that repeats goes on after its end.
    [[nodiscard]] std::int64_t restart_line() const noexcept { return restart_line_; }
    /// Follows the song's tempo changes, jumps and stops. Slow: not for the audio thread.
    [[nodiscard]] SongLength song_length(std::uint32_t sample_rate) const;
    [[nodiscard]] std::uint64_t song_frames(std::uint32_t sample_rate) const {
        return song_length(sample_rate).frames;
    }
    /// Patterns that are never played because of the limits.
    [[nodiscard]] std::size_t dropped_patterns() const noexcept { return dropped_patterns_; }

    /// Whether a slot holds a module that takes notes from patterns.
    [[nodiscard]] bool playable(std::int64_t module) const noexcept;
    /// Pitch of a cell with a note, or with "set pitch", with the module's tuning.
    [[nodiscard]] std::int32_t pitch_of(std::int32_t module,
                                        const core::NoteEvent& event) const noexcept;
    /// How much higher a module plays than written, in 1/256 semitones.
    [[nodiscard]] std::int32_t tuning_of(std::int64_t module) const noexcept;

private:
    /// What sounds on one track of a pattern slot or a supertrack. Outlives the pattern's end.
    struct Track {
        static constexpr std::int32_t no_module = -1;

        std::int32_t module = no_module;
        modules::NoteId note = 0;
        std::uint8_t key = 0;   ///< 1-based note.
        bool held = false;      ///< No note off was sent yet.
        std::uint64_t lane = 0; ///< See modules::Event. Never changes.
        std::size_t slot = 0;   ///< Of the pattern that began the note.

        /// Effects no longer reach the note, which must have been released.
        void detach() noexcept {
            module = no_module;
            note = 0;
        }
    };

    /// What effects do on the current line only.
    struct LineEffects {
        std::uint16_t retrigger = 0; ///< In ticks.
        std::uint16_t cut_tick = 0;
        bool cuts_note = false;
        bool cuts_velocity = false;
        bool vibrato = false;
    };

    /// A cell of the current line that is still to be played.
    struct Delayed {
        core::NoteEvent event;
        bool waiting = false;
    };

    /// Effect memory. A pattern inherits what forget() leaves from an earlier one.
    struct Effects {
        static constexpr std::int32_t default_slide_speed = 4 * 256; ///< Four semitones per tick.

        std::int32_t pitch = 0;
        std::int32_t bend_base = 0; ///< The pitch without the bend.
        std::int32_t target_pitch = 0;
        std::int32_t last_target = 0; ///< The last note, or that of the last slide to a note.
        std::int32_t slide_speed = default_slide_speed;
        std::int32_t velocity = 0;
        std::int32_t velocity_slide = 0;
        std::uint32_t vibrato_phase = 0; ///< 0x10000 is one period.
        std::uint16_t vibrato = 0;       ///< Parameter.
        std::uint16_t arpeggio = 0;
        bool sliding = false;
        bool has_arpeggio = false; ///< Its pitch may still sound.
        LineEffects line;

        /// The bend stays as it is.
        void slide_to(std::int32_t next) noexcept {
            bend_base += next - pitch;
            pitch = next;
        }
        /// What a jump and the start of a pattern reset.
        void forget() noexcept {
            slide_speed = default_slide_speed;
            vibrato = 0;
        }
    };

    /// Tempo and order of the lines, which effects change.
    struct Flow {
        std::int32_t bpm = 0;
        std::int32_t ticks_per_line = 0;
        std::uint8_t jump_mode = 0;
        bool stop = false;
        std::optional<std::int64_t> jump; ///< Line that follows the current one.

        [[nodiscard]] static bool changed_by(std::uint8_t effect) noexcept;
        /// `start` is the first line of the effect's pattern.
        void apply(std::uint8_t effect, std::uint16_t value, std::int64_t line,
                   std::int64_t start) noexcept;
    };

    struct Tuning {
        std::int32_t finetune = 0;
        std::int32_t relative_note = 0;
    };

    struct Entry {
        const core::Pattern* pattern = nullptr;
        std::int64_t start = 0;
        std::int64_t end = 0;
        std::size_t first_track = 0;
        std::size_t slot = 0;       ///< In the project.
        std::size_t source = 0;     ///< The slot that holds the pattern: another one for a clone.
        std::size_t supertrack = 0; ///< Index into supertracks_, if there are any.
        bool silent = false;        ///< The song leaves it out: muted, or before its first line.
    };

    /// Its row of effect memory has the same index.
    struct Supertrack {
        std::int32_t row = 0; ///< On the timeline.
        std::size_t first_track = 0;
        std::uint32_t tracks = 0; ///< Of its widest pattern.
        bool active = false;      ///< Something plays or still sounds.
    };

    struct Playing {
        std::size_t entry = 0;
        std::size_t row = 0;     ///< Of delayed_.
        std::size_t effects = 0; ///< Row of effect memory.
    };

    static constexpr std::size_t no_entry = static_cast<std::size_t>(-1);

    [[nodiscard]] Flow initial_flow() const noexcept;
    /// Whether a pattern plays when its line comes.
    [[nodiscard]] bool heard(const Entry& entry) const noexcept {
        return alone_ ? entry.slot == *alone_ : !entry.silent;
    }
    [[nodiscard]] bool plays_at(const Entry& entry, std::int64_t line) const noexcept {
        return entry.start <= line && line < entry.end && heard(entry);
    }
    /// Start with the first tick of a line.
    void begin_at(std::int64_t line) noexcept;
    /// Moves on by a line in a pattern that plays alone. False if there is nothing left to play.
    bool advance_alone(std::optional<std::int64_t> jump, SequencerSink& sink) noexcept;
    /// Gives the entries their tracks.
    void place_tracks();
    [[nodiscard]] Playing playing_at(std::size_t entry, std::size_t row) const noexcept {
        return {entry, row, shares_tracks_ ? entries_[entry].supertrack : row};
    }
    /// Calls a function with the tracks and effects of everything that plays.
    template <typename Function> void for_each_track(Function function) noexcept;
    void find_active_supertracks() noexcept;
    /// Handles a cell on a track of a pattern.
    void play_cell(const core::NoteEvent& event, const Playing& playing, std::size_t track,
                   SequencerSink& sink) noexcept;
    void rewind(std::int64_t line) noexcept;
    void jump_to(std::int64_t line, SequencerSink& sink) noexcept;
    void finish(SequencerSink& sink) noexcept;
    void select_patterns(SequencerSink& sink) noexcept;
    void play_line(SequencerSink& sink) noexcept;
    /// Plays delayed cells up to a part of the current tick, and finds the next one.
    void play_due(std::uint32_t part, SequencerSink& sink) noexcept;
    void find_next_delay() noexcept;
    /// When a delayed cell is due, in parts of a tick after the start of the line.
    [[nodiscard]] std::uint32_t due(const core::NoteEvent& event) const noexcept;
    /// Carries out the effects that choose what a cell contains.
    [[nodiscard]] core::NoteEvent resolve(core::NoteEvent event, const Entry& entry,
                                          std::uint32_t track, std::uint32_t line) noexcept;
    /// Carries out the effects that change patterns, but only until the next start.
    void change_patterns(const core::NoteEvent& event, const Entry& entry,
                         std::uint32_t line) noexcept;
    void write_random_value(const Entry& entry, std::uint32_t track, std::uint32_t line,
                            std::uint32_t first) noexcept;
    [[nodiscard]] std::uint32_t random_between(std::uint32_t a, std::uint32_t b) noexcept;
    void handle(const core::NoteEvent& event, Track& track, Effects& effects,
                SequencerSink& sink) noexcept;
    /// Ends the sound of one module.
    void stop_module(std::int32_t module, SequencerSink& sink) noexcept;
    void set_effect(const core::NoteEvent& event, std::int32_t module, const Track& track,
                    Effects& effects, SequencerSink& sink) noexcept;
    void set_tuning(std::size_t module, std::uint16_t value) noexcept;
    void continue_effects(Track& track, Effects& effects, SequencerSink& sink) noexcept;
    /// Plays the pitch and velocity in `effects`.
    void start_note(std::int32_t module, std::uint8_t key, Track& track, Effects& effects,
                    SequencerSink& sink) noexcept;
    static void send_pitch(const Track& track, std::int32_t pitch, SequencerSink& sink) noexcept;
    static void send_velocity(const Track& track, std::int32_t velocity,
                              SequencerSink& sink) noexcept;
    void free_row(const Playing& playing) noexcept;
    /// For a pattern that didn't play before.
    void begin_pattern(const Playing& playing) noexcept;
    /// Ends the notes of a pattern whose time is over, unless it keeps them.
    void end_pattern(const Playing& playing, SequencerSink& sink) noexcept;
    [[nodiscard]] static bool keeps_notes(const Entry& entry) noexcept {
        return (entry.pattern->appearance & core::Pattern::flag_keep_notes) != 0;
    }
    /// For continue_from(): takes over tracks and effects, and ends notes whose track is gone.
    void copy_supertracks(Sequencer& earlier, SequencerSink& sink) noexcept;
    /// For continue_from(): ends notes on supertracks whose pattern no longer holds them.
    void release_orphans(SequencerSink& sink) noexcept;
    void release_all(SequencerSink& sink) noexcept;
    static void release(Track& track, SequencerSink& sink) noexcept;

    [[nodiscard]] std::size_t entry_of_slot(std::size_t slot) const noexcept {
        return slot < entry_of_slot_.size() ? entry_of_slot_[slot] : no_entry;
    }
    [[nodiscard]] Effects& effects_at(const Playing& playing, std::size_t track) noexcept {
        return effects_[playing.effects * tracks_per_row_ + track];
    }

    [[nodiscard]] Delayed& delayed_at(const Playing& playing, std::size_t track) noexcept {
        return delayed_[playing.row * tracks_per_row_ + track];
    }

    [[nodiscard]] std::uint8_t& began_note_at(const Playing& playing, std::size_t track) noexcept {
        return began_note_[playing.row * tracks_per_row_ + track];
    }

    std::shared_ptr<const core::Project> project_;
    LivePatterns live_;
    std::vector<Entry> entries_; ///< In playing order: by start, then by end.
    std::vector<std::size_t> entry_of_slot_;
    std::vector<Supertrack> supertracks_;
    std::vector<Playing> playing_patterns_;
    std::vector<Track> tracks_;
    std::vector<Effects> effects_;
    std::vector<Delayed> delayed_;
    /// Whether a pattern began a note on a track and hasn't ended it since. Like delayed_.
    std::vector<std::uint8_t> began_note_;
    std::vector<std::uint8_t> row_used_;
    std::vector<Tuning> tuning_; ///< By module slot.
    std::size_t tracks_per_row_ = 0;
    std::size_t next_entry_ = 0;
    std::size_t dropped_patterns_ = 0;
    std::int64_t song_lines_ = 0;
    std::int64_t line_ = 0;
    std::int32_t tick_ = 0; ///< Within the line.
    Flow flow_;
    std::uint32_t next_delay_ = tick_parts;
    modules::Random random_;
    modules::NoteId last_note_ = 0;
    std::uint8_t options_ = 0;         ///< Set by effect 34.
    std::optional<std::size_t> alone_; ///< See start_pattern().
    std::size_t next_alone_ = 0;
    std::int64_t restart_line_ = 0;
    std::int32_t start_bpm_ = 0;
    std::int32_t start_ticks_ = 0;
    bool shares_tracks_ = false; ///< The project has supertracks.
    bool ignores_jumps_ = false;
    bool output_playable_ = false;
    bool ends_other_notes_ = true;
    bool waiting_ = false; ///< The line may have delayed cells that weren't played yet.
    bool playing_ = false;
    bool loop_ = false;
    bool endless_ = false;
};

} // namespace tracker::engine
