#pragma once

#include <cstdint>

namespace tracker::modules {

/// Mixes all bits of a number. From SplitMix64, a published generator in the public domain.
[[nodiscard]] constexpr std::uint64_t mix_bits(std::uint64_t value) noexcept {
    value = (value ^ value >> 30U) * 0xBF58476D1CE4E5B9U;
    value = (value ^ value >> 27U) * 0x94D049BB133111EBU;
    return value ^ value >> 31U;
}

/// SplitMix64. The same seed always gives the same numbers.
class Random {
public:
    constexpr explicit Random(std::uint64_t seed = 0) noexcept : state_(seed) {}

    /// 0 if the limit is 0.
    constexpr std::uint32_t below(std::uint32_t limit) noexcept {
        state_ += 0x9E3779B97F4A7C15U;
        return static_cast<std::uint32_t>((mix_bits(state_) >> 32U) * limit >> 32U);
    }

private:
    std::uint64_t state_;
};

} // namespace tracker::modules
