#pragma once

#include "app/session.h"

#include <array>
#include <cstdint>

namespace tracker::app {

/// How the panels share the window: the pattern on top, the controllers beside the modules in the
/// middle, and the timeline at the bottom. A panel with nothing is hidden.
struct Arrangement {
    static constexpr std::int32_t whole = 1000;

    std::int32_t pattern = 400;     ///< Of the height.
    std::int32_t timeline = 230;    ///< The same. The middle gets the rest.
    std::int32_t controllers = 360; ///< Of the width of the middle.

    [[nodiscard]] std::int32_t middle() const noexcept { return whole - pattern - timeline; }
    [[nodiscard]] bool valid() const noexcept;
    [[nodiscard]] bool shows(Panel panel) const noexcept;
    [[nodiscard]] bool shows_all() const noexcept;
    /// The first visible panel. There always is one.
    [[nodiscard]] Panel first() const noexcept;
    /// Makes a panel visible if it isn't, with its size from `full`, which shows all.
    void reveal(Panel panel, const Arrangement& full) noexcept;

    bool operator==(const Arrangement&) const = default;
};

/// Arrangements that a shortcut calls up. The order is that of "next layout".
enum class LayoutPreset : std::uint8_t {
    all,
    timeline,
    pattern,
    modules_and_controllers,
    controllers,
    modules,
    count
};

[[nodiscard]] Arrangement arrange(LayoutPreset preset, const Arrangement& full) noexcept;
/// The preset that shows the same panels, or `all`.
[[nodiscard]] LayoutPreset preset_of(const Arrangement& arrangement) noexcept;
/// The one after or before, in a circle.
[[nodiscard]] LayoutPreset neighbour(LayoutPreset preset, int direction) noexcept;

/// Whole pixels for each share. A share above 0 gets at least `least`, or as much as the others if
/// there isn't enough for all.
[[nodiscard]] std::array<float, 3> distribute(std::array<std::int32_t, 3> shares, float total,
                                              float least) noexcept;

/// Where a divider lands that is dragged to `position`, between 0 and `limit`: at one of the ends,
/// which hides a panel, or at least `least` away from both.
[[nodiscard]] float snap_divider(float position, float limit, float least) noexcept;

/// The share for a divider at `position`. It is 0 or `limit` only at the ends.
[[nodiscard]] std::int32_t divider_share(float position, float end, std::int32_t limit) noexcept;

} // namespace tracker::app
