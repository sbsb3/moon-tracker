// Written from the output of SunVox 2.1.4d; see docs/event-modules.md.

#pragma once

#include "modules/basic_module.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace tracker::modules {

/// Sends notes on later, and again more quietly. Every repetition is a note of its own, so that a
/// long one can overlap with its echoes.
class EventDelay {
public:
    /// Notes don't repeat with shorter delays: that would only cost time.
    static constexpr std::uint32_t min_repeat_frames = 64;

    struct Settings {
        std::uint32_t frames = 1; ///< The delay, at least 1.
        std::int32_t wet = 256;   ///< Both of these scale the velocity, and 256 keeps it.
        std::int32_t volume = 256;
        std::int32_t feedback = 0; ///< 32768 repeats forever.
    };

    /// Allocates, and forgets everything.
    void prepare();
    /// Takes an event that arrives `offset` frames after the start of the block. Ends all notes at
    /// once if it says so.
    void receive(const Event& event, EventOutput& output) noexcept;
    /// Sends what is due in a segment, and moves on by its length.
    void advance(const Segment& segment, const Settings& settings, EventOutput& output) noexcept;
    /// For when nobody listens any more.
    void forget() noexcept;

private:
    struct Item {
        Event event;
        std::uint64_t time = 0; ///< When it arrived.
    };

    /// A few notes, without order.
    class NoteSet {
    public:
        [[nodiscard]] bool full() const noexcept { return count_ == notes_.size(); }
        [[nodiscard]] std::size_t size() const noexcept { return count_; }
        [[nodiscard]] std::span<const NoteId> all() const noexcept {
            return std::span(notes_).first(count_);
        }
        void add(NoteId note) noexcept { notes_[count_++] = note; }
        /// False if it isn't there.
        bool remove(NoteId note) noexcept;
        void clear() noexcept { count_ = 0; }

    private:
        std::array<NoteId, 256> notes_{};
        std::size_t count_ = 0;
    };

    void push(const Event& event, std::uint64_t time) noexcept;
    void send(Event event, const Settings& settings, std::uint32_t offset,
              EventOutput& output) noexcept;

    std::vector<Item> queue_; ///< A ring, in the order of time.
    std::size_t first_ = 0;
    std::size_t count_ = 0;
    std::uint64_t now_ = 0;
    NoteSet open_;     ///< Notes that began in the queue, and whose end isn't in it yet.
    NoteSet sounding_; ///< Notes that were sent and haven't ended.
};

} // namespace tracker::modules
