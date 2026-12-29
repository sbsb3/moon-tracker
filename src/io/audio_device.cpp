#include "io/audio_device.h"

#include <miniaudio.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <utility>

namespace tracker::io {

namespace {

using Clock = std::chrono::steady_clock;

constexpr ma_uint32 stereo = 2;
constexpr std::size_t chunk_frames = 1024;
constexpr auto retry_interval = std::chrono::seconds(1);

std::string describe(const char* action, ma_result result) {
    return std::string("can't ") + action + ": " + ma_result_description(result);
}

/// A device whose name contains the text. Null if there is none.
const ma_device_info* find(std::span<const ma_device_info> devices, const std::string& text) {
    const auto found = std::find_if(devices.begin(), devices.end(), [&](const auto& device) {
        return std::string(device.name).find(text) != std::string::npos;
    });
    return found == devices.end() ? nullptr : &*found;
}

/// Without the one that makes no sound.
std::vector<ma_backend> backends() {
    std::array<ma_backend, MA_BACKEND_COUNT> found{};
    std::size_t count = 0;
    if (ma_get_enabled_backends(found.data(), found.size(), &count) != MA_SUCCESS) {
        return {};
    }
    std::vector<ma_backend> result(found.begin(),
                                   found.begin() + static_cast<std::ptrdiff_t>(count));
    std::erase_if(result, [](ma_backend backend) {
        return backend == ma_backend_null || backend == ma_backend_custom;
    });
    return result;
}

/// Uses the named driver, or any that works if there is none of this name or it isn't running.
ma_result init_context(const std::string& driver, ma_context& context) {
    if (!driver.empty()) {
        for (const auto backend : backends()) {
            if (driver == ma_get_backend_name(backend) &&
                ma_context_init(&backend, 1, nullptr, &context) == MA_SUCCESS) {
                return MA_SUCCESS;
            }
        }
    }
    return ma_context_init(nullptr, 0, nullptr, &context);
}

struct DeviceList {
    std::span<const ma_device_info> outputs;
    std::span<const ma_device_info> inputs;
};

/// The list is valid until the next call.
DeviceList list(ma_context& context) {
    ma_device_info* outputs = nullptr;
    ma_device_info* inputs = nullptr;
    ma_uint32 output_count = 0;
    ma_uint32 input_count = 0;
    if (ma_context_get_devices(&context, &outputs, &output_count, &inputs, &input_count) !=
        MA_SUCCESS) {
        return {};
    }
    return {{outputs, output_count}, {inputs, input_count}};
}

std::string name_of(const ma_device& device, ma_device_type type) {
    std::array<char, MA_MAX_DEVICE_NAME_LENGTH + 1> name{};
    // It only reads, but its parameter isn't const.
    ma_device_get_name(const_cast<ma_device*>(&device), type, name.data(), name.size(), nullptr);
    return name.data();
}

} // namespace

struct AudioDevice::State {
    AudioConfig config;
    Callback callback;
    ma_context context{};
    ma_device device{};
    bool has_context = false;
    bool has_device = false;
    bool on_fallback = false; ///< A device chosen by name is missing.
    Clock::time_point last_try;

    std::atomic<bool> lost{false};
    std::atomic<bool> rerouted{false};
    std::atomic<std::int64_t> longest_gap{0}; ///< Nanoseconds.

    // For the audio thread.
    Clock::time_point last_callback;
    std::array<std::array<float, chunk_frames>, 4> channels{};

    ~State() {
        close_device();
        if (has_context) {
            ma_context_uninit(&context);
        }
    }

    void close_device() noexcept {
        if (has_device) {
            ma_device_uninit(&device); // Waits for the callback.
            has_device = false;
        }
        lost = false;
        rerouted = false;
    }

    std::string open_device();
    std::string start_device(const ma_device_config& settings);
    void process(float* output, const float* input, std::size_t frames) noexcept;
    static void on_data(ma_device* device, void* output, const void* input, ma_uint32 frames);
    static void on_notification(const ma_device_notification* notification);
};

std::string AudioDevice::State::open_device() {
    last_try = Clock::now();
    on_fallback = false;
    const bool by_name = !config.output.empty() || (config.record && !config.input.empty());
    const auto devices = by_name ? list(context) : DeviceList{};
    const ma_device_info* output = nullptr;
    const ma_device_info* input = nullptr;
    if (!config.output.empty()) {
        output = find(devices.outputs, config.output);
        on_fallback = output == nullptr;
    }
    if (config.record && !config.input.empty()) {
        input = find(devices.inputs, config.input);
        on_fallback = on_fallback || input == nullptr;
    }

    auto settings =
        ma_device_config_init(config.record ? ma_device_type_duplex : ma_device_type_playback);
    settings.sampleRate = config.sample_rate;
    settings.periodSizeInFrames = config.buffer_frames;
    settings.performanceProfile = ma_performance_profile_low_latency;
    settings.playback.pDeviceID = output ? &output->id : nullptr;
    settings.playback.format = ma_format_f32;
    settings.playback.channels = stereo;
    settings.capture.pDeviceID = input ? &input->id : nullptr;
    settings.capture.format = ma_format_f32;
    settings.capture.channels = stereo;
    settings.dataCallback = on_data;
    settings.notificationCallback = on_notification;
    settings.pUserData = this;
    auto error = start_device(settings);
    if (!error.empty() && config.record) {
        // Rather than no sound at all. The user may not allow recording, for example.
        settings.deviceType = ma_device_type_playback;
        error = start_device(settings);
    }
    return error;
}

std::string AudioDevice::State::start_device(const ma_device_config& settings) {
    if (const auto result = ma_device_init(&context, &settings, &device); result != MA_SUCCESS) {
        return describe("open the audio device", result);
    }
    has_device = true;
    last_callback = {};
    if (const auto result = ma_device_start(&device); result != MA_SUCCESS) {
        close_device();
        return describe("start the audio device", result);
    }
    return {};
}

void AudioDevice::State::process(float* output, const float* input, std::size_t frames) noexcept {
    const auto now = Clock::now();
    if (last_callback != Clock::time_point{}) {
        const std::int64_t gap = std::chrono::nanoseconds(now - last_callback).count();
        if (gap > longest_gap.load(std::memory_order_relaxed)) {
            longest_gap.store(gap, std::memory_order_relaxed);
        }
    }
    last_callback = now;

    for (std::size_t done = 0; done < frames;) {
        const std::size_t count = std::min(frames - done, chunk_frames);
        AudioBlock block;
        block.left = std::span(channels[0]).first(count);
        block.right = std::span(channels[1]).first(count);
        if (input) {
            for (std::size_t i = 0; i < count; ++i) {
                channels[2][i] = input[(done + i) * stereo];
                channels[3][i] = input[(done + i) * stereo + 1];
            }
            block.input_left = std::span(channels[2]).first(count);
            block.input_right = std::span(channels[3]).first(count);
        }
        callback(block);
        for (std::size_t i = 0; i < count; ++i) {
            output[(done + i) * stereo] = channels[0][i];
            output[(done + i) * stereo + 1] = channels[1][i];
        }
        done += count;
    }
}

void AudioDevice::State::on_data(ma_device* device, void* output, const void* input,
                                 ma_uint32 frames) {
    static_cast<State*>(device->pUserData)
        ->process(static_cast<float*>(output), static_cast<const float*>(input), frames);
}

/// Comes from any thread, where the device can't be closed. So this only leaves a note for poll().
void AudioDevice::State::on_notification(const ma_device_notification* notification) {
    auto& state = *static_cast<State*>(notification->pDevice->pUserData);
    if (notification->type == ma_device_notification_type_stopped) {
        state.lost = true;
    } else if (notification->type == ma_device_notification_type_rerouted) {
        state.rerouted = true;
    }
}

AudioDevice::AudioDevice() = default;
AudioDevice::~AudioDevice() = default;

std::string AudioDevice::open(const AudioConfig& config, Callback callback) {
    close();
    auto state = std::make_unique<State>();
    state->config = config;
    state->callback = std::move(callback);
    const ma_backend null_backend = ma_backend_null;
    if (const auto result = config.simulate
                                ? ma_context_init(&null_backend, 1, nullptr, &state->context)
                                : init_context(config.driver, state->context);
        result != MA_SUCCESS) {
        return describe("use the audio system", result);
    }
    state->has_context = true;
    state_ = std::move(state);
    return state_->open_device();
}

void AudioDevice::close() noexcept { state_.reset(); }

bool AudioDevice::poll() {
    if (!state_) {
        return false;
    }
    if (state_->lost) {
        state_->close_device();
        static_cast<void>(state_->open_device()); // Tried again below if it fails.
        return true;
    }
    if (state_->rerouted.exchange(false)) {
        return true;
    }
    if ((state_->has_device && !state_->on_fallback) ||
        Clock::now() - state_->last_try < retry_interval) {
        return false;
    }
    if (state_->has_device) {
        // Leave the fallback alone until everything that was asked for is back.
        state_->last_try = Clock::now();
        const auto& config = state_->config;
        const auto devices = list(state_->context);
        if (!find(devices.outputs, config.output) ||
            (config.record && !find(devices.inputs, config.input))) {
            return false;
        }
        state_->close_device();
    }
    static_cast<void>(state_->open_device());
    return state_->has_device;
}

bool AudioDevice::running() const noexcept { return state_ && state_->has_device && !state_->lost; }

std::string AudioDevice::driver() const {
    return state_ ? ma_get_backend_name(state_->context.backend) : std::string();
}

std::uint32_t AudioDevice::device_rate() const noexcept {
    return state_ && state_->has_device ? state_->device.playback.internalSampleRate : 0;
}

std::string AudioDevice::output_name() const {
    return state_ && state_->has_device ? name_of(state_->device, ma_device_type_playback)
                                        : std::string();
}

bool AudioDevice::recording() const noexcept {
    return running() && state_->device.type == ma_device_type_duplex;
}

std::string AudioDevice::input_name() const {
    return recording() ? name_of(state_->device, ma_device_type_capture) : std::string();
}

double AudioDevice::longest_gap() noexcept {
    return state_ ? static_cast<double>(state_->longest_gap.exchange(0)) / 1.0e9 : 0.0;
}

double AudioDevice::buffered() const noexcept {
    if (!state_ || !state_->has_device) {
        return 0.0;
    }
    const auto& playback = state_->device.playback;
    return static_cast<double>(playback.internalPeriodSizeInFrames) * playback.internalPeriods /
           playback.internalSampleRate;
}

std::vector<std::string> AudioDevice::drivers() {
    std::vector<std::string> names;
    for (const auto backend : backends()) {
        names.emplace_back(ma_get_backend_name(backend));
    }
    return names;
}

AudioDeviceNames AudioDevice::names(const std::string& driver) {
    AudioDeviceNames result;
    ma_context context;
    if (init_context(driver, context) != MA_SUCCESS) {
        return result;
    }
    const auto devices = list(context);
    for (const auto& device : devices.outputs) {
        result.outputs.emplace_back(device.name);
    }
    for (const auto& device : devices.inputs) {
        result.inputs.emplace_back(device.name);
    }
    ma_context_uninit(&context);
    return result;
}

} // namespace tracker::io
