#pragma once

#include "io/midi_input.h"

#include <RtMidi.h>

#include <memory>
#include <string>
#include <vector>

/// What MIDI input and output share.
namespace tracker::io {

/// Replaces RtMidi's messages on the standard error stream. Every caller checks the result itself.
inline void ignore_midi_error(RtMidiError::Type /*type*/, const std::string& /*text*/,
                              void* /*data*/) {}

/// An RtMidiIn or RtMidiOut. Null if MIDI isn't available.
template <typename Client> std::unique_ptr<Client> make_midi_client() {
    std::vector<RtMidi::Api> apis;
    RtMidi::getCompiledApi(apis);
    if (apis.empty() || apis.front() == RtMidi::RTMIDI_DUMMY) {
        return nullptr;
    }
    try {
        auto client = std::make_unique<Client>();
        client->setErrorCallback(ignore_midi_error);
        return client;
    } catch (const RtMidiError&) {
        return nullptr;
    }
}

inline std::vector<std::string> midi_port_names(RtMidi& client) {
    std::vector<std::string> names;
    const unsigned count = client.getPortCount();
    for (unsigned i = 0; i < count; ++i) {
        names.push_back(client.getPortName(i));
    }
    return names;
}

/// The name for everybody outside of this folder.
inline std::string stable_midi_name(const std::string& name) {
#ifdef __APPLE__
    return name; // It has no such number, so one at the end belongs to it.
#else
    return MidiInput::without_number(name);
#endif
}

} // namespace tracker::io
