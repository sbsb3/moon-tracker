#pragma once

#include "io/midi_schedule.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace tracker::io {

/// Sends MIDI messages to any number of ports at the right time, and follows devices as they come
/// and go. Messages for ports that aren't there are lost.
class MidiOutput {
public:
    /// Gives a port the ID that messages have. Ports with the same name get the same one, and only
    /// the first of them is used.
    using Identify = std::function<std::uint64_t(const std::string& port)>;
    /// Gets the next message, or returns false. Runs on a thread of this object.
    using Source = std::function<bool(TimedMidi&)>;

    MidiOutput();
    ~MidiOutput();
    MidiOutput(const MidiOutput&) = delete;
    MidiOutput& operator=(const MidiOutput&) = delete;

    /// Starts sending. What the source has already is too old and gets lost.
    void open(Identify identify, Source source);
    /// Ends the notes that sound, and closes everything.
    void close() noexcept;
    /// The ports to use, by their IDs. They stay from one open() to the next.
    void want(std::vector<std::uint64_t> ports);
    /// Sends everything later by this much, in nanoseconds.
    void set_delay(std::int64_t delay) noexcept;
    /// Opens ports that are wanted, and closes those that are gone or no longer needed. Call it
    /// about once a second. True if anything changed.
    bool poll();

    /// The ports that are open.
    [[nodiscard]] std::vector<std::string> open_ports() const;
    /// Every port there is, with names as those of MidiInput.
    [[nodiscard]] static std::vector<std::string> names();

private:
    struct State;
    std::vector<std::uint64_t> wanted_;
    std::int64_t delay_ = 0;
    std::unique_ptr<State> state_;
};

} // namespace tracker::io
