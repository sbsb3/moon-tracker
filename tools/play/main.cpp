// Plays a .sunvox song or a project in real time, with notes and controllers from MIDI.

#include "editor/module_tools.h"
#include "engine/player.h"
#include "formats/file_io.h"
#include "formats/project_file.h"
#include "io/audio_device.h"
#include "io/midi_input.h"
#include "io/midi_output.h"
#include "tests/random_edits.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace {

using tracker::engine::EngineConfig;
using tracker::engine::MidiMap;
using tracker::engine::Player;

volatile std::sig_atomic_t interrupted = 0;

void on_interrupt(int /*signal*/) { interrupted = 1; }

void print(const std::string& text) { std::puts(text.c_str()); }
void print_error(const std::string& text) { std::fputs((text + "\n").c_str(), stderr); }

int usage() {
    print_error(
        "usage: tracker_play [OPTIONS] INPUT\n"
        "       tracker_play --list\n"
        "Plays a .sunvox song or a project until it ends or Ctrl+C is pressed.\n"
        "  --list             show the audio devices and MIDI ports\n"
        "  --device NAME      play on the device whose name contains this\n"
        "  --listen           let Input modules hear the system's sound input\n"
        "  --input NAME       the same with the input whose name contains this\n"
        "  --rate HZ          sample rate, 48000 unless told otherwise\n"
        "  --buffer FRAMES    size of the audio buffer, 256 unless told otherwise\n"
        "  --line LINE        start here\n"
        "  --loop             start again after the last line\n"
        "  --seconds MAX      stop after this time\n"
        "  --midi MODULE      play this module, given by its number, from every MIDI channel\n"
        "  --map CC=MODULE:N  let a MIDI controller change controller N of a module\n"
        "  --mute             keep the device silent\n"
        "  --simulate         run without an audio device\n"
        "  --edit             change the song at random all the time, to test the engine");
    return 2;
}

struct Options {
    std::filesystem::path input;
    tracker::io::AudioConfig audio;
    MidiMap midi;
    bool use_midi = false;
    bool loop = false;
    bool mute = false;
    bool edit = false;
    std::uint32_t line = 0;
    std::optional<std::uint32_t> seconds;
};

template <typename T> bool parse(std::string_view text, T& value) {
    const auto* const end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

/// CC=MODULE:CONTROLLER
bool parse_mapping(std::string_view text, MidiMap& map) {
    const auto equals = text.find('=');
    const auto colon = text.find(':');
    if (equals == std::string_view::npos || colon == std::string_view::npos || colon < equals) {
        return false;
    }
    MidiMap::Controller entry;
    if (!parse(text.substr(0, equals), entry.number) || entry.number > 127 ||
        !parse(text.substr(equals + 1, colon - equals - 1), entry.module) ||
        !parse(text.substr(colon + 1), entry.controller) || entry.controller == 0) {
        return false;
    }
    map.controllers.push_back(entry);
    return map.controllers.size() <= MidiMap::max_controllers;
}

std::optional<Options> parse_options(std::span<const std::filesystem::path> arguments) {
    Options options;
    while (arguments.size() > 1) {
        const auto name = arguments[0].string();
        arguments = arguments.subspan(1);
        if (name == "--loop") {
            options.loop = true;
            continue;
        }
        if (name == "--mute") {
            options.mute = true;
            continue;
        }
        if (name == "--listen") {
            options.audio.record = true;
            continue;
        }
        if (name == "--simulate") {
            options.audio.simulate = true;
            continue;
        }
        if (name == "--edit") {
            options.edit = true;
            continue;
        }
        if (arguments.size() < 2) {
            return std::nullopt;
        }
        const auto value = arguments[0].string();
        arguments = arguments.subspan(1);
        bool valid = false;
        if (name == "--device") {
            options.audio.output = value;
            valid = true;
        } else if (name == "--input") {
            options.audio.input = value;
            options.audio.record = true;
            valid = true;
        } else if (name == "--rate") {
            valid = parse(value, options.audio.sample_rate) &&
                    options.audio.sample_rate >= EngineConfig::min_sample_rate &&
                    options.audio.sample_rate <= EngineConfig::max_sample_rate;
        } else if (name == "--buffer") {
            valid = parse(value, options.audio.buffer_frames) &&
                    options.audio.buffer_frames >= 16 && options.audio.buffer_frames <= 16384;
        } else if (name == "--line") {
            valid = parse(value, options.line);
        } else if (name == "--seconds") {
            valid = parse(value, options.seconds.emplace());
        } else if (name == "--midi") {
            std::uint32_t module = 0;
            valid = parse(value, module);
            options.midi.note_modules = {};
            options.midi.add_notes(module);
            options.use_midi = true;
        } else if (name == "--map") {
            valid = parse_mapping(value, options.midi);
            options.use_midi = true;
        }
        if (!valid) {
            return std::nullopt;
        }
    }
    if (arguments.size() != 1 || arguments[0].string().starts_with("--")) {
        return std::nullopt;
    }
    options.input = arguments[0];
    return options;
}

int list_devices() {
    const auto show = [](const char* title, const std::vector<std::string>& names) {
        print(title);
        for (const auto& name : names) {
            print("  " + tracker::formats::printable(name));
        }
    };
    const auto audio = tracker::io::AudioDevice::names();
    show("Audio outputs:", audio.outputs);
    show("Audio inputs:", audio.inputs);
    show("MIDI inputs:", tracker::io::MidiInput::names());
    show("MIDI outputs:", tracker::io::MidiOutput::names());
    return 0;
}

int play(const Options& options) {
    const auto file = tracker::formats::read_file(options.input);
    if (!file.error.empty()) {
        print_error("error: " + file.error);
        return 1;
    }
    auto song = tracker::formats::read_song(file.bytes);
    for (const auto& issue : song.issues) {
        print_error("import: " + issue.message);
    }
    if (!song.value) {
        print_error("error: " + song.error);
        return 1;
    }

    auto project = std::move(*song.value);
    Player player(std::make_shared<const tracker::core::Project>(project),
                  {.sample_rate = options.audio.sample_rate, .loop = options.loop});
    for (const auto& issue : player.issues()) {
        print_error("engine: " + tracker::formats::printable(issue));
    }
    // The song's own assignments come first. Without --midi, only it says who plays notes.
    auto map = tracker::editor::midi_map(project, 0);
    if (options.midi.note_modules != MidiMap{}.note_modules) {
        map.note_modules = options.midi.note_modules;
    }
    map.controllers.insert(map.controllers.end(), options.midi.controllers.begin(),
                           options.midi.controllers.end());
    player.set_midi_map(std::move(map));
    player.play(options.line);

    // Declared after the player, so that they stop before it goes.
    std::atomic<bool> rendered{false};
    tracker::io::MidiInput midi;
    tracker::io::MidiOutput midi_out;
    tracker::io::AudioDevice device;
    if (options.use_midi) {
        const auto every_port = [](const std::string&) { return true; };
        midi.open(every_port, [&player](const std::string&, std::span<const std::uint8_t> bytes) {
            tracker::engine::MidiMessage message;
            if (bytes.size() <= message.bytes.size()) {
                std::copy(bytes.begin(), bytes.end(), message.bytes.begin());
                message.size = static_cast<std::uint8_t>(bytes.size());
                player.send_midi(message);
            }
        });
        for (const auto& port : midi.open_ports()) {
            print("MIDI: " + tracker::formats::printable(port));
        }
    }
    // Before the sound, or the first notes would be lost.
    std::vector<std::uint64_t> ports;
    for (const auto& name : tracker::editor::midi_ports(project)) {
        ports.push_back(tracker::engine::midi_port_id(name));
    }
    midi_out.want(ports);
    if (!ports.empty()) {
        midi_out.open(tracker::engine::midi_port_id, [&player](tracker::io::TimedMidi& next) {
            tracker::engine::OutgoingMidi outgoing;
            if (!player.next_midi(outgoing)) {
                return false;
            }
            const auto& message = outgoing.message;
            next = {outgoing.port, message.bytes, message.size, message.time};
            return true;
        });
        for (const auto& port : midi_out.open_ports()) {
            print("Sending MIDI to " + tracker::formats::printable(port));
        }
    }
    const auto error =
        device.open(options.audio, [&, mute = options.mute](const tracker::io::AudioBlock& block) {
            player.hear(block.input_left, block.input_right);
            player.render(block.left, block.right);
            if (mute) {
                std::fill(block.left.begin(), block.left.end(), 0.0F);
                std::fill(block.right.begin(), block.right.end(), 0.0F);
            }
            rendered.store(true, std::memory_order_release);
        });
    if (!error.empty()) {
        print_error("error: " + error);
        return 1;
    }
    midi_out.set_delay(static_cast<std::int64_t>(device.buffered() * 1.0e9));
    print(std::format("Playing on {}, {:.1f} ms buffered",
                      tracker::formats::printable(device.output_name()),
                      device.buffered() * 1000.0));
    if (options.audio.record) {
        print(device.recording()
                  ? "Listening to " + tracker::formats::printable(device.input_name())
                  : std::string("No sound input"));
    }

    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    auto next_report = start + std::chrono::seconds(1);
    std::mt19937 random(1);
    std::uint64_t edits = 0;
    float worst = 0.0F;
    double worst_gap = 0.0;
    std::uint64_t late = 0;
    Player::Load load;
    static_cast<void>(player.load()); // The first block may be slow; it still counts as an overrun.
    while (interrupted == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(options.edit ? 2 : 20));
        const auto now = Clock::now();
        if (options.seconds && now - start >= std::chrono::seconds(*options.seconds)) {
            break;
        }
        if (options.edit) {
            tracker::tests::edit_randomly(project, random);
            player.set_project(std::make_shared<const tracker::core::Project>(project));
            ++edits;
        } else {
            player.poll();
        }
        if (now >= next_report) {
            next_report = now + std::chrono::seconds(1);
            if (device.poll()) {
                print("\nPlaying on " + tracker::formats::printable(device.output_name()));
                static_cast<void>(device.longest_gap());
            }
            if (options.use_midi && midi.poll()) {
                print("\nMIDI ports changed");
            }
            static_cast<void>(midi_out.poll());
            load = player.load();
            const double gap = device.longest_gap();
            late += gap > device.buffered() ? 1U : 0U;
            worst = std::max(worst, load.peak);
            worst_gap = std::max(worst_gap, gap);
            const auto status = player.status();
            std::fputs(std::format("\rline {:5}  {:3} BPM  load {:5.1f} %  peak {:5.1f} %  "
                                   "overruns {}  ",
                                   status.line, status.bpm, load.average * 100.0F,
                                   load.peak * 100.0F, load.overruns)
                           .c_str(),
                       stdout);
            std::fflush(stdout);
        }
        // With MIDI, the instruments can be played after the end.
        if (rendered.load(std::memory_order_acquire) && !player.status().playing &&
            !options.use_midi && !options.edit) {
            break;
        }
    }
    print("");
    if (load.modules.size() == project.modules.size()) {
        for (std::size_t i = 0; i < load.modules.size(); ++i) {
            if (load.modules[i] > 0.0F && project.modules[i]) {
                print(std::format("{:4} {:24} {:6.2f} %", i,
                                  tracker::formats::printable(project.modules[i]->name),
                                  load.modules[i] * 100.0F));
            }
        }
    }
    print(std::format("worst load {:.1f} %, {} overruns, longest gap {:.1f} ms, {} seconds with a "
                      "gap longer than the buffer, {} edits",
                      worst * 100.0F, player.load().overruns, worst_gap * 1000.0, late, edits));
    return 0;
}

int run(const std::vector<std::filesystem::path>& arguments) {
    try {
        if (arguments.size() == 1 && arguments[0] == "--list") {
            return list_devices();
        }
        const auto options = parse_options(arguments);
        if (!options) {
            return usage();
        }
        std::signal(SIGINT, on_interrupt);
        return play(*options);
    } catch (const std::exception& error) {
        print_error(std::string("error: ") + error.what());
        return 1;
    }
}

} // namespace

#ifdef _MSC_VER
// Plain main would lose file names outside the system code page.
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    return run(std::vector<std::filesystem::path>(argv + std::min(argc, 1), argv + argc));
}
