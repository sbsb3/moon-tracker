#include "modules/fourier.h"

#include <numbers>
#include <utility>

namespace tracker::modules {

void Fourier::prepare(std::size_t size) {
    order_.assign(size, 0);
    for (std::size_t i = 1; i < size; ++i) {
        order_[i] = order_[i / 2] / 2 + (i % 2 != 0 ? size / 2 : 0);
    }
    turns_.resize(size / 2);
    for (std::size_t i = 0; i < turns_.size(); ++i) {
        turns_[i] = std::polar(1.0, -2.0 * std::numbers::pi * static_cast<double>(i) /
                                        static_cast<double>(size));
    }
}

template <bool Backward> void Fourier::transform(std::span<Complex> values) const noexcept {
    const std::size_t size = order_.size();
    for (std::size_t i = 0; i < size; ++i) {
        if (order_[i] > i) {
            std::swap(values[i], values[order_[i]]);
        }
    }
    for (std::size_t half = 1; half < size; half *= 2) {
        const std::size_t stride = size / (2 * half);
        for (std::size_t first = 0; first < size; first += 2 * half) {
            for (std::size_t i = 0; i < half; ++i) {
                const Complex turn = turns_[i * stride];
                const double sine = Backward ? -turn.imag() : turn.imag();
                Complex& low = values[first + i];
                Complex& high = values[first + half + i];
                // Written out, since the operator also looks for infinities.
                const Complex moved{high.real() * turn.real() - high.imag() * sine,
                                    high.real() * sine + high.imag() * turn.real()};
                high = low - moved;
                low += moved;
            }
        }
    }
}

void Fourier::forward(std::span<Complex> values) const noexcept { transform<false>(values); }
void Fourier::backward(std::span<Complex> values) const noexcept { transform<true>(values); }

} // namespace tracker::modules
