#pragma once

#include "engine/engine.h"
#include "engine/midi_player.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace tracker::engine {

/// Lets another device start and stop the song by MIDI, set its tempo and move it. For the audio
/// thread. docs/sync.md describes what it does.
///
/// A MIDI clock is a tick: both have 24 per beat.
class MidiSync {
public:
    /// Whether a message is for this class.
    [[nodiscard]] static constexpr bool concerns(const MidiMessage& message) noexcept {
        return message.size > 0 && message.bytes[0] >= system;
    }
    /// While recording, a song that plays isn't started again or moved. True if the engine has cut
    /// all notes.
    bool handle(const MidiMessage& message, const MidiMap::Sync& sync, bool recording,
                Engine& engine) noexcept;
    /// Call it before each block, after its messages, with the time in nanoseconds.
    void update(std::int64_t now, const MidiMap::Sync& sync, Engine& engine) noexcept;
    /// Call it when the song was started from here, so that it has no common beginning with the
    /// other device. The tempo is still followed.
    void started_here() noexcept;
    /// The tempo of the clock while the song follows it.
    [[nodiscard]] std::optional<std::int32_t> bpm() const noexcept;

private:
    static constexpr std::uint8_t system = 0xF0;
    static constexpr std::size_t max_times = 25; ///< One beat, and where it begins.

    void clock(std::int64_t time) noexcept;
    /// False if the song has ended by then.
    bool start(std::optional<std::int64_t> line, const MidiMap::Sync& sync,
               Engine& engine) noexcept;
    void set_tempo(double speed, Engine& engine) const noexcept;
    [[nodiscard]] bool heard_lately(std::int64_t now) const noexcept;

    std::array<std::int64_t, max_times> times_{}; ///< Of the latest clocks, as a ring.
    std::size_t next_time_ = 0;
    std::size_t time_count_ = 0;
    double interval_ = 0.0;   ///< Between clocks, in nanoseconds. 0 while it isn't known.
    std::int64_t clocks_ = 0; ///< Since the other device has started the song.
    double error_ = 0.0;      ///< How many ticks the song is behind, smoothed.
    std::int64_t updated_ = 0;
    bool following_ = false;               ///< The engine has its tempo from here.
    bool locked_ = false;                  ///< The song began together with the other device.
    std::optional<std::int64_t> position_; ///< Where to go on, in ticks.
};

} // namespace tracker::engine
