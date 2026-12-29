// Written from the output of SunVox 2.1.4d; see docs/filter-pro.md.

#pragma once

#include "modules/module.h"
#include "modules/random.h"

#include <cstdint>

namespace tracker::modules {

/// The LFO that Filter and Filter Pro have on their frequency. It moves in steps, for which the
/// module has the clock.
class FilterLfo {
public:
    /// Units of its frequency.
    enum Unit : std::uint8_t { own, milliseconds, hertz, tick, line, half_line, third_of_line };
    enum Waveform : std::uint8_t { sine, saw, falling_saw, square, noise };

    /// The first unit is 200 / 8192 Hz.
    static constexpr const char* unit_names = "Hz/41, ms, Hz, tick, line, line/2, line/3";
    static constexpr const char* waveform_names = "sine/saw/falling saw/square/random";
    static constexpr std::int32_t max_value = 256; ///< What value() counts as a full swing.

    /// Steps in a second.
    [[nodiscard]] static constexpr std::int32_t rate(std::int32_t unit) noexcept {
        return unit == milliseconds || unit == hertz ? 1000 : 200;
    }
    /// The phase for a value of "Set LFO phase", or for automation if that isn't negative. A whole
    /// cycle is 2^32.
    [[nodiscard]] static constexpr std::uint64_t phase(std::int32_t setting,
                                                       std::int32_t automation = -1) noexcept {
        return automation >= 0 ? static_cast<std::uint64_t>(automation) << 17U
                               : static_cast<std::uint64_t>(setting) << 24U;
    }

    /// How far the phase moves in one step. Only the part of a cycle counts.
    [[nodiscard]] static std::uint64_t step_size(std::int32_t unit, std::int32_t frequency,
                                                 const Timing& timing,
                                                 std::uint32_t sample_rate) noexcept;

    /// Off the audio thread, before anything else.
    void prepare(std::uint64_t seed, std::uint64_t phase, std::int32_t waveform) noexcept;
    void restart(std::uint64_t phase, std::int32_t waveform) noexcept;
    /// Shows the phase of the step before and moves on.
    void step(std::int32_t unit, std::int32_t frequency, std::int32_t waveform,
              const Timing& timing, std::uint32_t sample_rate) noexcept;
    /// Takes the value again, for a new waveform.
    void refresh(std::int32_t waveform) noexcept { sample(shown_, waveform); }

    /// From -255 to 255.
    [[nodiscard]] std::int32_t value() const noexcept { return value_; }

private:
    void sample(std::uint64_t phase, std::int32_t waveform) noexcept;

    std::uint64_t phase_ = 0; ///< At the next step.
    std::uint64_t shown_ = 0; ///< The phase that the value was taken from.
    std::int32_t value_ = 0;
    std::int32_t noise_ = 0; ///< The value of the random waveform.
    std::uint32_t half_ = 0; ///< The half cycle that it was drawn for.
    Random random_;
};

} // namespace tracker::modules
