#pragma once

#include "modules/basic_module.h"
#include "modules/fourier.h"

#include <vector>

namespace tracker::modules {

/// Listens for the pitch of its input, and sends it as a note.
class PitchDetector final : public BasicModule<PitchDetector, 12> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "pitch_detector",
        .name = "Pitch Detector",
        .sunvox_type = "Pitch Detector",
        .version = 1,
        .category = Category::misc,
        .audio_inputs = 2,
        .sends_events = true,
        .sends_notes = true,
    };

    enum Controller : std::uint8_t {
        algorithm,
        threshold,
        gain,
        microtones,
        finetune,
        filter_frequency,
        filter_rolloff,
        analysis_rate,
        buffer,
        overlap,
        sensitivity,
        record,
        controller_count
    };
    enum Algorithm : std::uint8_t { zero_crossing, autocorrelation, cepstrum, spectrum };

    static const std::array<ControllerInfo, controller_count> controller_info;

    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    static constexpr std::size_t smallest_buffer = 64;
    static constexpr std::size_t buffer_sizes = 7; ///< Each is twice as large as the last.

    struct FilterState {
        float low = 0.0F;
        float band = 0.0F;
    };
    /// Tables for one size of the buffer.
    struct Tables {
        Fourier fourier;
        std::vector<double> hann;
        std::vector<double> gauss;
    };

    void reset() noexcept;
    /// Takes over the settings of the analysis, and forgets what was heard before if it changes.
    void set_analysis() noexcept;
    void set_filter() noexcept;
    void set_hop() noexcept;
    void handle(const Event& event, EventOutput& output) noexcept;
    [[nodiscard]] float filter(float input) noexcept;
    void count_crossings(float input, std::uint32_t offset, EventOutput& output) noexcept;
    void collect(float input, std::uint32_t offset, EventOutput& output) noexcept;
    void store(float value, std::uint32_t offset, EventOutput& output) noexcept;
    /// Finds the pitch in the latest samples.
    void analyse(std::uint32_t offset, EventOutput& output) noexcept;
    /// These return Hz, or 0 if there is no pitch.
    [[nodiscard]] double find_by_autocorrelation() noexcept;
    [[nodiscard]] double find_by_cepstrum() noexcept;
    [[nodiscard]] double find_by_spectrum() noexcept;
    /// The transform of what was heard, in work_.
    void transform(const std::vector<double>& window) noexcept;
    /// The shortest period that two of them look for, in samples.
    [[nodiscard]] std::size_t shortest_period() const noexcept;

    /// Starts a note or moves the one that sounds. `level` is that of the input, and
    /// `hertz` 0 if it has no pitch.
    void play(double hertz, double level, std::uint32_t offset, EventOutput& output) noexcept;
    void release(std::uint32_t offset, EventOutput& output) noexcept;

    std::uint32_t sample_rate_ = 44100;

    float filter_speed_ = 0.0F;
    std::array<FilterState, 4> filters_{};

    // Zero crossings.
    float last_input_ = 0.0F;
    float peak_ = 0.0F;
    std::uint32_t since_crossing_ = 0; ///< Frames, or beyond the longest period if there is none.
    double crossing_fraction_ = 0.0;   ///< How long before its frame the last crossing was.

    // The other algorithms.
    std::uint32_t analysis_hertz_ = 12000;
    std::size_t size_index_ = 0;
    std::uint32_t size_ = 256; ///< Samples in an analysis.
    std::uint32_t hop_ = 128;  ///< Samples from one to the next.
    std::uint32_t since_analysis_ = 0;
    std::uint32_t resample_position_ = 0; ///< In 1 / sample_rate_ of a sample.
    std::array<float, 4> recent_{};       ///< The last frames, for the resampling.
    std::vector<float> heard_;            ///< A ring.
    std::uint32_t write_ = 0;
    std::vector<double> samples_; ///< What is analysed, in order.
    std::vector<double> curve_;   ///< In which an algorithm looks for a peak.
    std::vector<Fourier::Complex> work_;
    std::array<Tables, buffer_sizes> tables_;

    NoteId note_ = 0; ///< The one that sounds, or 0.
    NoteId last_note_ = 0;
    std::int32_t sent_pitch_ = 0;
    std::int32_t sent_velocity_ = 0;
};

} // namespace tracker::modules
