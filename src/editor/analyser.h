#pragma once

#include "modules/fourier.h"

#include <cstddef>
#include <span>
#include <vector>

namespace tracker::editor {

/// Shows which frequencies a sound contains.
class Analyser {
public:
    static constexpr double lowest_level = -72.0; ///< Decibels, at the bottom of the picture.

    /// Allocates. The size is that of the pieces of sound, a power of two.
    explicit Analyser(std::size_t size);

    /// The level of the sound, from 0 to 1, in each column of a picture that goes from 20 Hz to
    /// 22050 Hz; see place_of_frequency(). 1 is a sine at full scale. The sound needs as many
    /// values as the size says; otherwise, and at a rate of 0, the picture is empty.
    void draw(std::span<const float> sound, double rate, std::span<float> columns);

private:
    modules::Fourier fourier_;
    std::vector<double> window_;
    std::vector<modules::Fourier::Complex> values_;
    std::vector<double> levels_; ///< From 0 to 1, by place in the spectrum.
};

} // namespace tracker::editor
