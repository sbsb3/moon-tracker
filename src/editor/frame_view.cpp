#include "editor/frame_view.h"

#include <algorithm>
#include <cmath>

namespace tracker::editor {

namespace {

/// A view of `count` frames that begins near `first`.
FrameView make_view(double first, std::size_t count, std::size_t total) {
    if (count >= total) {
        return {};
    }
    const auto last = static_cast<double>(total - count);
    return {static_cast<std::size_t>(std::llround(std::clamp(first, 0.0, last))), count};
}

} // namespace

FrameRange visible_frames(const FrameView& view, std::size_t total) {
    if (view.count == 0 || view.count >= total) {
        return {0, total};
    }
    const auto first = std::min(view.first, total - view.count);
    return {first, first + view.count};
}

FrameView zoom_view(const FrameView& view, std::size_t total, double factor, double around) {
    const auto shown = visible_frames(view, total);
    if (shown.count() == 0) {
        return {};
    }
    const auto before = static_cast<double>(shown.count());
    const double least = static_cast<double>(std::min(min_visible_frames, total));
    const double count = std::round(std::clamp(before / factor, least, static_cast<double>(total)));
    const double place = std::clamp((around - static_cast<double>(shown.first)) / before, 0.0, 1.0);
    return make_view(static_cast<double>(shown.first) + place * (before - count),
                     static_cast<std::size_t>(count), total);
}

FrameView scroll_view(const FrameView& view, std::size_t total, double frames) {
    const auto shown = visible_frames(view, total);
    return make_view(static_cast<double>(shown.first) + frames, shown.count(), total);
}

FrameView view_of(const FrameRange& frames, std::size_t total) {
    const auto count = std::max(frames.count(), min_visible_frames);
    const auto more = static_cast<double>(count - frames.count());
    return make_view(static_cast<double>(frames.first) - more / 2, count, total);
}

} // namespace tracker::editor
