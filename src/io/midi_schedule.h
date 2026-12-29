#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>

namespace tracker::io {

/// A MIDI message for a port.
struct TimedMidi {
    std::uint64_t port = 0; ///< An ID that the user of MidiOutput gives to ports.
    std::array<std::uint8_t, 3> bytes{};
    std::uint8_t size = 0;
    std::int64_t time = 0; ///< In nanoseconds of std::chrono::steady_clock.

    [[nodiscard]] std::span<const std::uint8_t> data() const noexcept {
        return std::span(bytes).first(std::min<std::size_t>(size, bytes.size()));
    }
};

/// Keeps messages until they are due.
class MidiSchedule {
public:
    /// Messages for the same time stay in order.
    void add(const TimedMidi& message) {
        const auto place = std::ranges::upper_bound(waiting_, message.time, {}, &TimedMidi::time);
        waiting_.insert(place, message);
    }
    /// The next message, if its time has come.
    [[nodiscard]] std::optional<TimedMidi> take(std::int64_t now) {
        if (waiting_.empty() || waiting_.front().time > now) {
            return std::nullopt;
        }
        const auto message = waiting_.front();
        waiting_.pop_front();
        return message;
    }
    void clear() { waiting_.clear(); }

private:
    std::deque<TimedMidi> waiting_;
};

/// Knows which keys of a device are down, so that they can be let go when it closes.
class HeldKeys {
public:
    void follow(std::span<const std::uint8_t> message) {
        if (message.size() != 3 || message[0] < 0x80 || message[0] >= 0xA0 || message[1] > 127) {
            return;
        }
        const bool down = message[0] >= 0x90 && message[2] != 0;
        held_.set((message[0] & 0x0FU) * keys + message[1], down);
    }
    /// Calls `send` with a message that ends each of them.
    template <typename Send> void release(Send send) {
        for (std::size_t i = 0; i < held_.size(); ++i) {
            if (held_.test(i)) {
                send(std::array<std::uint8_t, 3>{static_cast<std::uint8_t>(0x80U | (i / keys)),
                                                 static_cast<std::uint8_t>(i % keys), 64});
            }
        }
        held_.reset();
    }

private:
    static constexpr std::size_t keys = 128;
    std::bitset<16 * keys> held_;
};

} // namespace tracker::io
