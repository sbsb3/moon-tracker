#include "io/midi_input.h"

#include "io/rtmidi_tools.h"

#include <RtMidi.h>

#include <algorithm>
#include <mutex>
#include <utility>

namespace tracker::io {

struct MidiInput::State {
    struct Port {
        State* state = nullptr;
        std::string full_name;
        std::string name;
        std::unique_ptr<RtMidiIn> input;
    };

    Wanted wanted;
    Callback callback;
    std::mutex mutex; ///< Ports may use a thread each.
    std::unique_ptr<RtMidiIn> scanner;
    /// Last, so that they close before the rest goes. Each keeps its address for on_message().
    std::vector<std::unique_ptr<Port>> ports;

    static void on_message(double /*time*/, std::vector<unsigned char>* message, void* data) {
        const auto& port = *static_cast<const Port*>(data);
        auto& state = *port.state;
        if (message && !message->empty()) {
            const std::scoped_lock lock(state.mutex);
            state.callback(port.name, *message);
        }
    }
};

MidiInput::MidiInput() = default;
MidiInput::~MidiInput() = default;

void MidiInput::open(Wanted wanted, Callback callback) {
    close();
    state_ = std::make_unique<State>();
    state_->wanted = std::move(wanted);
    state_->callback = std::move(callback);
    state_->scanner = make_midi_client<RtMidiIn>();
    poll();
}

void MidiInput::close() noexcept { state_.reset(); }

bool MidiInput::poll() {
    if (!state_ || !state_->scanner) {
        return false;
    }
    const auto names = midi_port_names(*state_->scanner);
    bool changed = std::erase_if(state_->ports, [&](const auto& port) {
                       return std::find(names.begin(), names.end(), port->full_name) == names.end();
                   }) > 0;
    for (std::size_t i = 0; i < names.size(); ++i) {
        const auto& name = names[i];
        const bool open = std::any_of(state_->ports.begin(), state_->ports.end(),
                                      [&](const auto& port) { return port->full_name == name; });
        if (open || name.empty() || !state_->wanted(stable_midi_name(name))) {
            continue;
        }
        auto port = std::make_unique<State::Port>(
            State::Port{state_.get(), name, stable_midi_name(name), make_midi_client<RtMidiIn>()});
        auto& input = port->input;
        if (!input) {
            continue;
        }
        input->ignoreTypes(true, false, true); // Not the clock.
        input->setCallback(&State::on_message, port.get());
        try {
            input->openPort(static_cast<unsigned>(i));
        } catch (const RtMidiError&) {
            continue;
        }
        if (input->isPortOpen()) { // Otherwise another program may have it. Try again next time.
            state_->ports.push_back(std::move(port));
            changed = true;
        }
    }
    return changed;
}

std::vector<std::string> MidiInput::open_ports() const {
    std::vector<std::string> result;
    if (state_) {
        for (const auto& port : state_->ports) {
            result.push_back(port->name);
        }
    }
    return result;
}

std::vector<std::string> MidiInput::names() {
    const auto input = make_midi_client<RtMidiIn>();
    auto result = input ? midi_port_names(*input) : std::vector<std::string>{};
    std::transform(result.begin(), result.end(), result.begin(), stable_midi_name);
    return result;
}

std::string MidiInput::without_number(std::string_view name) {
    const auto space = name.find_last_not_of("0123456789:");
    if (space == std::string_view::npos || space == 0 || name[space] != ' ' ||
        space + 1 == name.size()) {
        return std::string(name);
    }
    return std::string(name.substr(0, space));
}

} // namespace tracker::io
