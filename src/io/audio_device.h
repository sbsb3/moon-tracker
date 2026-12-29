#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace tracker::io {

struct AudioConfig {
    /// One of AudioDevice::drivers(). If it is empty or the system doesn't have it, the first one
    /// that it does have.
    std::string driver;
    std::string output; ///< Part of a device name. Empty for the system's default.
    std::string input;  ///< The same, for recording.
    /// If there is no device for it, the sound plays without; see AudioDevice::recording().
    bool record = false;
    std::uint32_t sample_rate = 48000; ///< Converted if the device uses another.
    std::uint32_t buffer_frames = 256;
    /// Runs in real time without a sound card, for tests.
    bool simulate = false;
};

/// One block of stereo sound. The inputs are empty unless something is recorded.
struct AudioBlock {
    std::span<const float> input_left;
    std::span<const float> input_right;
    std::span<float> left;
    std::span<float> right;
};

struct AudioDeviceNames {
    std::vector<std::string> outputs;
    std::vector<std::string> inputs;
};

/// Plays sound on a device, and survives its removal.
///
/// If the system's default device changes, the sound moves with it. If a device disappears, poll()
/// opens the default one, and goes back when a device chosen by name returns. The sample rate stays
/// the same throughout.
class AudioDevice {
public:
    /// Runs on the audio thread. It must not throw, wait or allocate.
    using Callback = std::function<void(const AudioBlock&)>;

    AudioDevice();
    ~AudioDevice();
    AudioDevice(const AudioDevice&) = delete;
    AudioDevice& operator=(const AudioDevice&) = delete;

    /// Starts playing. Returns an error message, or nothing. After an error for lack of a device,
    /// poll() goes on trying.
    [[nodiscard]] std::string open(const AudioConfig& config, Callback callback);
    /// Stops. The callback doesn't run any more afterwards.
    void close() noexcept;
    /// Handles lost and returned devices. Call it regularly, from the thread that opened the
    /// device. True if the device changed.
    bool poll();

    [[nodiscard]] bool running() const noexcept;
    /// The one in use. Empty if there is none.
    [[nodiscard]] std::string driver() const;
    /// Of the device itself. The sound is converted if it isn't that of the configuration.
    [[nodiscard]] std::uint32_t device_rate() const noexcept;
    [[nodiscard]] std::string output_name() const;
    /// Whether the callback gets sound from a device.
    [[nodiscard]] bool recording() const noexcept;
    /// Empty if nothing is recorded.
    [[nodiscard]] std::string input_name() const;
    /// The longest time between two callbacks since the last call, in seconds. If it is longer than
    /// the sound that the device had buffered, there was a dropout.
    [[nodiscard]] double longest_gap() noexcept;
    /// How much sound the device buffers, in seconds.
    [[nodiscard]] double buffered() const noexcept;

    /// The systems for sound that this build knows, such as "WASAPI". Not all of them must be
    /// there.
    [[nodiscard]] static std::vector<std::string> drivers();
    /// `driver` is as in AudioConfig.
    [[nodiscard]] static AudioDeviceNames names(const std::string& driver = {});

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace tracker::io
