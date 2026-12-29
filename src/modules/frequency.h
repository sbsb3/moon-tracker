#pragma once

#include <cstdint>

namespace tracker::modules {

/// Phase step per output frame, with 16 fractional bits, for a pitch value. One waveform cycle of
/// the Generator is 16 or 32 steps. Pitches outside the usable range are clamped.
[[nodiscard]] std::uint64_t phase_step(std::int32_t pitch, std::uint32_t sample_rate) noexcept;

/// Steps per second for a pitch in quarter units, 768 to the octave. Pitch 0 gives 535232.
[[nodiscard]] std::uint32_t steps_per_second(std::int32_t quarter_pitch) noexcept;

/// The same in eighths of a step, which newer modules of SunVox use, and for lower pitches too.
[[nodiscard]] std::uint64_t eighth_steps_per_second(std::int32_t quarter_pitch) noexcept;

} // namespace tracker::modules
