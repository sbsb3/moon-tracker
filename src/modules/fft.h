#pragma once

#include "modules/basic_module.h"
#include "modules/fourier.h"
#include "modules/random.h"

#include <vector>

namespace tracker::modules {

/// Takes the sound apart into frequencies, changes these and puts it together again.
class Fft final : public BasicModule<Fft, 17> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "fft",
        .name = "FFT",
        .sunvox_type = "FFT",
        .version = 1,
        .category = Category::effect,
        .audio_inputs = 2,
        .audio_outputs = 2,
    };

    enum Controller : std::uint8_t {
        rate,
        stereo,
        buffer,
        overlap,
        feedback,
        noise_reduction,
        phase_gain,
        all_pass,
        spread,
        random_phase,
        random_phase_lite,
        shift,
        deform1,
        deform2,
        high_pass,
        low_pass,
        volume,
        controller_count
    };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] bool begin_again() noexcept override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    static constexpr std::size_t buffer_sizes = 8;
    static constexpr std::size_t smallest_buffer = 64;
    static constexpr std::size_t history = 4; ///< Samples that a resampled one depends on.

    /// Tables for one size of the buffer.
    struct Tables {
        Fourier fourier;
        std::vector<double> window;
    };
    struct Channel {
        std::vector<double> heard; ///< The latest samples, the newest at the end.
        std::vector<double> ready; ///< The output from now on, of which later frames add more.
        std::vector<double> last;  ///< The frame before, without a window. For the feedback.
        std::array<float, history + 1> recent_input{};
        std::array<float, history + 1> recent_output{};
    };

    /// Takes over the settings of the buffer, and forgets the sound.
    void reset() noexcept;
    static void clear(Channel& channel) noexcept;
    void handle(const Event& event) noexcept;
    void render(const Segment& segment) noexcept;
    /// Takes a sample of every channel at the module's own rate, and gives those that are ready.
    [[nodiscard]] std::array<float, max_channels>
    step(const std::array<float, max_channels>& input) noexcept;
    void transform(Channel& channel) noexcept;
    /// These change the lower half of the spectrum, in work_.
    void change_spectrum() noexcept;
    void spread_bins(std::span<Fourier::Complex> bins) noexcept;
    void turn_phases(std::span<Fourier::Complex> bins) noexcept;
    void shift_bins(std::span<Fourier::Complex> bins) noexcept;
    void deform(std::span<Fourier::Complex> bins) noexcept;
    void filter(std::span<Fourier::Complex> bins) noexcept;

    [[nodiscard]] std::size_t channels() const noexcept {
        return values_[stereo] != 0 ? max_channels : 1;
    }
    /// How many bins the spectrum moves.
    [[nodiscard]] std::int32_t shift_distance() const noexcept;

    std::uint32_t sample_rate_ = 44100;
    std::uint32_t own_rate_ = 44100;
    std::uint32_t resample_position_ = 0; ///< In 1 / sample_rate_ of a sample of our own rate.
    std::size_t size_ = 1024;             ///< Samples in a frame.
    std::size_t hop_ = 512;               ///< Samples from one frame to the next.
    std::size_t fill_ = 0;                ///< Samples since the last frame.
    std::size_t turned_ = 0;              ///< Phase of a spectrum shifted by one place, / size_.
    std::array<Channel, max_channels> channels_;
    std::vector<Fourier::Complex> work_;
    std::vector<Fourier::Complex> copy_;
    std::uint64_t seed_ = 0;
    std::array<Tables, buffer_sizes> tables_;
    const Tables* now_ = nullptr; ///< Those of the current size.
    Random random_;
};

} // namespace tracker::modules
