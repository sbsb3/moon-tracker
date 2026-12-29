#pragma once

#include <complex>
#include <cstddef>
#include <span>
#include <vector>

namespace tracker::modules {

/// Fast Fourier transforms of one size.
class Fourier {
public:
    using Complex = std::complex<double>;

    /// Allocates. The size is a power of two.
    void prepare(std::size_t size);
    [[nodiscard]] std::size_t size() const noexcept { return order_.size(); }

    /// Replaces as many values as size() says with their transform, which isn't scaled.
    void forward(std::span<Complex> values) const noexcept;
    /// The other way, also without a scale: both together multiply by size().
    void backward(std::span<Complex> values) const noexcept;

private:
    template <bool Backward> void transform(std::span<Complex> values) const noexcept;

    std::vector<std::size_t> order_; ///< Every index with its bits reversed.
    std::vector<Complex> turns_;     ///< One half of the circle, backward in time.
};

} // namespace tracker::modules
