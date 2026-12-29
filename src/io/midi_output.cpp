#include "io/midi_output.h"

#include "io/rtmidi_tools.h"

#include <RtMidi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// After windows.h.
#include <timeapi.h>
#endif

namespace tracker::io {

namespace {

constexpr std::chrono::milliseconds step{1};

/// Lets this thread wake up every millisecond. Windows would do so only every 15.6 ms.
class FineTimer {
public:
#ifdef _WIN32
    FineTimer() { timeBeginPeriod(1); }
    ~FineTimer() { timeEndPeriod(1); }
#else
    FineTimer() = default;
#endif
    FineTimer(const FineTimer&) = delete;
    FineTimer& operator=(const FineTimer&) = delete;
};

std::int64_t now() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

} // namespace

struct MidiOutput::State {
    struct Port {
        std::uint64_t id = 0;
        std::string full_name;
        std::string name;
        std::unique_ptr<RtMidiOut> output;
        HeldKeys held;

        void send(std::span<const std::uint8_t> bytes) {
            try {
                output->sendMessage(bytes.data(), bytes.size());
            } catch (const RtMidiError&) {
                return; // It may be gone, which poll() notices.
            }
            held.follow(bytes);
        }
        void end_notes() {
            // A copy, because send() changes the original.
            auto keys = std::exchange(held, {});
            keys.release([this](const auto& message) { send(message); });
        }
    };

    Identify identify;
    Source source;
    std::atomic<std::int64_t> delay{0};
    std::unique_ptr<RtMidiOut> scanner;
    MidiSchedule schedule; ///< For the thread alone.

    mutable std::mutex mutex; ///< Also for the wish to stop.
    std::condition_variable wake;
    bool stopping = false;
    std::vector<Port> ports; ///< Only the control thread changes the list.

    std::thread thread; ///< Last, because it uses the rest.

    void run() {
        const FineTimer timer;
        TimedMidi message;
        while (source(message)) {
        }
        std::unique_lock lock(mutex);
        while (!stopping) {
            while (source(message)) {
                message.time += delay.load(std::memory_order_relaxed);
                schedule.add(message);
            }
            const auto time = now();
            while (const auto due = schedule.take(time)) {
                const auto port = std::ranges::find(ports, due->port, &Port::id);
                if (port != ports.end()) {
                    port->send(due->data());
                }
            }
            wake.wait_for(lock, step, [this] { return stopping; });
        }
        for (auto& port : ports) {
            port.end_notes();
        }
    }
};

MidiOutput::MidiOutput() = default;
MidiOutput::~MidiOutput() { close(); }

void MidiOutput::open(Identify identify, Source source) {
    close();
    state_ = std::make_unique<State>();
    state_->identify = std::move(identify);
    state_->source = std::move(source);
    state_->delay = delay_;
    state_->scanner = make_midi_client<RtMidiOut>();
    poll();
    state_->thread = std::thread([state = state_.get()] { state->run(); });
}

void MidiOutput::close() noexcept {
    if (!state_) {
        return;
    }
    if (state_->thread.joinable()) {
        {
            const std::scoped_lock lock(state_->mutex);
            state_->stopping = true;
        }
        state_->wake.notify_all();
        state_->thread.join();
    }
    state_.reset();
}

void MidiOutput::want(std::vector<std::uint64_t> ports) {
    wanted_ = std::move(ports);
    poll();
}

void MidiOutput::set_delay(std::int64_t delay) noexcept {
    delay_ = delay;
    if (state_) {
        state_->delay = delay;
    }
}

bool MidiOutput::poll() {
    if (!state_ || !state_->scanner) {
        return false;
    }
    auto& ports = state_->ports;
    if (wanted_.empty() && ports.empty()) {
        return false; // Looking for devices is slow.
    }
    const auto names = midi_port_names(*state_->scanner);
    bool changed = false;
    {
        const std::scoped_lock lock(state_->mutex);
        changed = std::erase_if(ports, [&](State::Port& port) {
                      const bool gone = std::ranges::find(names, port.full_name) == names.end();
                      const bool stays =
                          !gone && std::ranges::find(wanted_, port.id) != wanted_.end();
                      if (!stays && !gone) {
                          port.end_notes();
                      }
                      return !stays;
                  }) > 0;
    }
    for (std::size_t i = 0; i < names.size(); ++i) {
        auto name = stable_midi_name(names[i]);
        const auto id = state_->identify(name);
        // Only this thread changes the list, so it can be read without the lock.
        if (names[i].empty() || std::ranges::find(wanted_, id) == wanted_.end() ||
            std::ranges::find(ports, id, &State::Port::id) != ports.end()) {
            continue;
        }
        auto output = make_midi_client<RtMidiOut>();
        if (!output) {
            continue;
        }
        try {
            output->openPort(static_cast<unsigned>(i)); // Slow, so without the lock.
        } catch (const RtMidiError&) {
            continue;
        }
        if (output->isPortOpen()) { // Otherwise another program may have it. Try again next time.
            const std::scoped_lock lock(state_->mutex);
            ports.push_back({id, names[i], std::move(name), std::move(output), {}});
            changed = true;
        }
    }
    return changed;
}

std::vector<std::string> MidiOutput::open_ports() const {
    std::vector<std::string> result;
    if (state_) {
        for (const auto& port : state_->ports) {
            result.push_back(port.name);
        }
    }
    return result;
}

std::vector<std::string> MidiOutput::names() {
    const auto output = make_midi_client<RtMidiOut>();
    auto result = output ? midi_port_names(*output) : std::vector<std::string>{};
    std::ranges::transform(result, result.begin(), stable_midi_name);
    return result;
}

} // namespace tracker::io
