#include "editor/analyser.h"

#include "editor/instrument.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace tracker::editor {

Analyser::Analyser(std::size_t size) : window_(size), values_(size), levels_(size / 2 + 1) {
    fourier_.prepare(size);
    for (std::size_t i = 0; i < size; ++i) {
        window_[i] = 0.5 - 0.5 * std::cos(2 * std::numbers::pi * static_cast<double>(i) /
                                          static_cast<double>(size));
    }
}

void Analyser::draw(std::span<const float> sound, double rate, std::span<float> columns) {
    std::ranges::fill(columns, 0.0F);
    if (sound.size() != window_.size() || !(rate > 0) || columns.empty()) {
        return;
    }
    for (std::size_t i = 0; i < sound.size(); ++i) {
        // A module can send anything, also infinity.
        values_[i] = std::isfinite(sound[i]) ? static_cast<double>(sound[i]) * window_[i] : 0.0;
    }
    fourier_.forward(values_);
    // The window halves the sum of a sine, and the other half of the spectrum has the same again.
    const double scale = 4.0 / static_cast<double>(sound.size());
    for (std::size_t i = 0; i < levels_.size(); ++i) {
        const double decibels = 20 * std::log10(std::max(std::abs(values_[i]) * scale, 1e-9));
        levels_[i] = std::clamp(1 - decibels / lowest_level, 0.0, 1.0);
    }
    const double places = static_cast<double>(sound.size()) / rate; // For each Hz.
    const auto last = static_cast<double>(levels_.size() - 1);
    const auto count = static_cast<double>(columns.size());
    const auto between = [&](double place) {
        const auto below = static_cast<std::size_t>(place);
        const auto above = std::min(below + 1, levels_.size() - 1);
        const double part = place - static_cast<double>(below);
        return levels_[below] * (1 - part) + levels_[above] * part;
    };
    double from = frequency_at_place(0.0) * places;
    for (std::size_t i = 0; i < columns.size() && from <= last; ++i) {
        const double to =
            std::min(frequency_at_place(static_cast<double>(i + 1) / count) * places, last);
        // Low columns are narrower than a place in the spectrum, and high ones have many.
        double level = std::max(between(from), between(to));
        for (auto place = static_cast<std::size_t>(std::ceil(from));
             static_cast<double>(place) < to; ++place) {
            level = std::max(level, levels_[place]);
        }
        columns[i] = static_cast<float>(level);
        from = frequency_at_place(static_cast<double>(i + 1) / count) * places;
    }
}

} // namespace tracker::editor
