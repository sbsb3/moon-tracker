#pragma once

#include "engine/spsc_queue.h"
#include "modules/module.h"

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace tracker::engine {

/// A place in the song between two lines.
struct SongPosition {
    static constexpr std::uint32_t parts = 65536;

    std::int64_t line = 0;
    std::uint32_t part = 0; ///< Below `parts`, after the line began.
};

/// Something that was played live, with the place in the song at which it was heard.
struct Performed {
    enum class Type : std::uint8_t { note_on, note_off, controller };

    Type type = Type::note_on;
    std::uint8_t number = 0;  ///< Key, zero-based, or SunVox controller number.
    std::uint16_t value = 0;  ///< Velocity, 0 to 256, or an automation value.
    std::uint32_t module = 0; ///< Slot.
    std::uint32_t take = 0;   ///< The recording that it belongs to.
    modules::NoteId note = 0;
    SongPosition position{};
    std::int32_t bend = 0; ///< Of a note when it began, in 1/256 semitones above its key.
};

/// Carries what is played from the audio thread to the control thread.
class Performance {
public:
    // For the audio thread.

    void begin(std::uint32_t take) noexcept { take_ = take; }
    void add(Performed performed) noexcept {
        performed.take = take_;
        if (!queue_.push(performed)) {
            lost_.fetch_add(1, std::memory_order_relaxed);
        }
    }

    // For the control thread.

    [[nodiscard]] bool pop(Performed& performed) noexcept { return queue_.pop(performed); }
    /// How many didn't fit since the last call.
    [[nodiscard]] std::uint32_t take_lost() noexcept {
        return lost_.exchange(0, std::memory_order_relaxed);
    }

private:
    static constexpr std::size_t capacity = 4096;

    SpscQueue<Performed, capacity> queue_;
    std::atomic<std::uint32_t> lost_{0};
    std::uint32_t take_ = 0;
};

} // namespace tracker::engine
