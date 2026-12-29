#pragma once

#include "editor/midi_settings.h"
#include "engine/player.h"
#include "engine/spsc_queue.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace tracker::app {

enum class FileKind : std::uint8_t {
    open_song,
    save_song,
    export_wav,
    export_midi,
    open_sound,
    open_ogg,
    open_module,
    save_module,
    open_brush,
    save_brush,
    open_theme,
    save_theme
};

/// Neither a path nor an error means that the user changed their mind.
struct ChosenFile {
    std::filesystem::path path;
    std::string error; ///< Not empty if no dialog could be shown.
};

using MidiQueue = engine::SpscQueue<engine::MidiMessage, 1024>;

struct SoundSettings {
    static constexpr std::array<std::uint32_t, 4> rates{44100, 48000, 88200, 96000};

    std::string driver; ///< Empty for the one that suits the system best.
    std::string output; ///< Empty for the system's default.
    std::uint32_t sample_rate = 48000;
    std::uint32_t buffer_frames = 256;
    editor::MidiSettings midi;
    bool listen = false; ///< Record sound for Input modules.
    std::string input;   ///< Where from. Empty for the system's default.

    /// Without an effect if it isn't one of `rates`.
    void set_sample_rate(std::int64_t rate) {
        if (std::ranges::find(rates, rate) != rates.end()) {
            sample_rate = static_cast<std::uint32_t>(rate);
        }
    }

    bool operator==(const SoundSettings&) const = default;
};

/// What the interface needs from the system. Tests replace it. All functions are called from the
/// interface's thread.
class Platform {
public:
    Platform() = default;
    Platform(const Platform&) = delete;
    Platform& operator=(const Platform&) = delete;
    virtual ~Platform() = default;

    /// Calls `done` on the interface's thread, either at once or between two frames.
    virtual void choose_file(FileKind kind, const std::filesystem::path& suggestion,
                             std::function<void(const ChosenFile&)> done) = 0;

    /// Starts sound and MIDI input. Both use the player from other threads until stop_sound().
    /// MIDI messages go through the filter of the settings to the player, and to `midi` for the
    /// interface. What the player sends to MIDI devices goes to those of play_devices().
    virtual void start_sound(engine::Player& player, MidiQueue& midi,
                             const SoundSettings& settings) = 0;
    virtual void stop_sound() = 0;
    /// Handles devices that come and go. Returns a description of what is in use, or the problem.
    [[nodiscard]] virtual std::string poll_sound() = 0;
    /// The systems for sound that can be chosen.
    [[nodiscard]] virtual std::vector<std::string> drivers() = 0;
    /// Of a driver; empty for the default one.
    [[nodiscard]] virtual std::vector<std::string> outputs(const std::string& driver) = 0;
    [[nodiscard]] virtual std::vector<std::string> inputs(const std::string& driver) = 0;
    /// The ports for MIDI input that exist. Some can have the same name.
    [[nodiscard]] virtual std::vector<std::string> midi_inputs() = 0;
    /// Those that are open now. Another program may keep one for itself.
    [[nodiscard]] virtual std::vector<std::string> open_midi_inputs() = 0;

    /// The names of the MIDI ports that the song plays. Those that don't exist may come later.
    virtual void play_devices(const std::vector<std::string>& ports) = 0;
    /// The ports for MIDI output that exist.
    [[nodiscard]] virtual std::vector<std::string> midi_outputs() = 0;

    /// The key that the user's keyboard has where a US keyboard has this one.
    [[nodiscard]] virtual ImGuiKey key_at(ImGuiKey key) const { return key; }
};

} // namespace tracker::app
