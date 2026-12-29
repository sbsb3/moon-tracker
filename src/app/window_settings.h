#pragma once

#include <algorithm>
#include <cstdint>

namespace tracker::app {

/// The program's window, and how the mouse behaves in it.
struct WindowSettings {
    static constexpr std::int32_t min_rate = 10;
    static constexpr std::int32_t max_rate = 240;
    static constexpr std::int32_t min_double_click = 100;
    static constexpr std::int32_t max_double_click = 1000;

    std::int32_t frame_rate = 0;     ///< The highest one, per second; 0 for that of the screen.
    std::int32_t double_click = 300; ///< Longest time between the clicks, in milliseconds.
    /// When the program ended, without the borders and before scaling by the system.
    std::int32_t width = 1280;
    std::int32_t height = 800;
    bool maximized = false;

    void set_frame_rate(std::int64_t value) {
        frame_rate = value <= 0 ? 0 : clamp(value, min_rate, max_rate);
    }
    void set_double_click(std::int64_t value) {
        double_click = clamp(value, min_double_click, max_double_click);
    }
    void set_size(std::int64_t wanted_width, std::int64_t wanted_height) {
        width = clamp(wanted_width, 320, 16384);
        height = clamp(wanted_height, 240, 16384);
    }

    bool operator==(const WindowSettings&) const = default;

private:
    static std::int32_t clamp(std::int64_t value, std::int32_t min, std::int32_t max) {
        return static_cast<std::int32_t>(std::clamp<std::int64_t>(value, min, max));
    }
};

} // namespace tracker::app
