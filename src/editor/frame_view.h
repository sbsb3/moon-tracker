#pragma once

#include <cstddef>

/// Which part of a sample a picture shows.
namespace tracker::editor {

struct FrameView {
    std::size_t first = 0;
    std::size_t count = 0; ///< 0 shows everything, also when the sample changes.

    bool operator==(const FrameView&) const = default;
};

struct FrameRange {
    std::size_t first = 0;
    std::size_t end = 0;

    [[nodiscard]] std::size_t count() const noexcept { return end - first; }
    bool operator==(const FrameRange&) const = default;
};

/// Fewer frames than these are only shown if the sample has no more.
inline constexpr std::size_t min_visible_frames = 16;

/// What is shown of a sample with this many frames. Always lies within it.
[[nodiscard]] FrameRange visible_frames(const FrameView& view, std::size_t total);
/// Shows frames `factor` times as wide. The place `around` stays where it is, if it can.
[[nodiscard]] FrameView zoom_view(const FrameView& view, std::size_t total, double factor,
                                  double around);
/// Moves by a number of frames, as far as it can.
[[nodiscard]] FrameView scroll_view(const FrameView& view, std::size_t total, double frames);
/// Shows just these frames, or a few more around them.
[[nodiscard]] FrameView view_of(const FrameRange& frames, std::size_t total);

} // namespace tracker::editor
