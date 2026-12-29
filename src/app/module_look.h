#pragma once

#include "core/project.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace tracker::app {

using core::ModulePicture;

/// What the modules show of their sound, and where they can be put.
struct ModuleLook {
    static constexpr std::int32_t max_grid = 256;
    static constexpr std::int32_t key_step = 16; ///< Without a grid.

    bool level = true;
    ModulePicture picture = ModulePicture::oscilloscope; ///< Of modules without one of their own.
    std::int32_t grid = 0; ///< Distance between its lines in the song's units, or 0 for none.

    void set_grid(std::int64_t value) {
        grid = static_cast<std::int32_t>(std::clamp<std::int64_t>(value, 0, max_grid));
    }
    /// The nearest place that a module can have, along one axis.
    [[nodiscard]] double nearest(double position) const {
        return grid > 1 ? std::round(position / grid) * grid : std::round(position);
    }
    /// How far a key moves a module: to the next line of the grid. The direction is -1, 0 or 1.
    [[nodiscard]] std::int32_t step(std::int32_t position, int direction) const {
        if (direction == 0 || grid <= 1) {
            return direction * key_step;
        }
        const auto beyond = (position % grid + grid) % grid; // The last line before the module.
        return direction > 0 ? grid - beyond : (beyond == 0 ? -grid : -beyond);
    }

    bool operator==(const ModuleLook&) const = default;
};

} // namespace tracker::app
