#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace tracker::io {

/// Receives MIDI from any number of ports, and follows devices as they come and go.
class MidiInput {
public:
    /// Says for the name of a port whether to listen to it.
    using Wanted = std::function<bool(const std::string& port)>;
    /// Gets the name of the port and one complete message, without System Exclusive. Runs on
    /// threads of the MIDI system, but never on two at once.
    using Callback = std::function<void(const std::string& port, std::span<const std::uint8_t>)>;

    MidiInput();
    ~MidiInput();
    MidiInput(const MidiInput&) = delete;
    MidiInput& operator=(const MidiInput&) = delete;

    /// Listens to every port that is wanted, now or later. The others stay free for other programs.
    void open(Wanted wanted, Callback callback);
    void close() noexcept;
    /// Opens new ports and closes those that are gone. Call it about once a second. True if
    /// anything changed.
    bool poll();

    /// The ports that are open.
    [[nodiscard]] std::vector<std::string> open_ports() const;
    /// Every port there is. Empty without MIDI support too.
    ///
    /// All names are without the numbers that Windows and Linux give to ports, because those change
    /// when other devices come and go. So two devices of the same kind can have the same name.
    [[nodiscard]] static std::vector<std::string> names();

    /// Cuts off a number such as " 1" or " 20:0" at the end.
    [[nodiscard]] static std::string without_number(std::string_view name);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace tracker::io
