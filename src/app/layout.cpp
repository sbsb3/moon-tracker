#include "app/layout.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace tracker::app {

namespace {
constexpr std::array panels{Panel::pattern, Panel::modules, Panel::controllers, Panel::timeline};
} // namespace

bool Arrangement::valid() const noexcept {
    const auto share = [](std::int32_t value) { return value >= 0 && value <= whole; };
    return share(pattern) && share(timeline) && share(controllers) && middle() >= 0;
}

bool Arrangement::shows(Panel panel) const noexcept {
    switch (panel) {
    case Panel::pattern:
        return pattern > 0;
    case Panel::timeline:
        return timeline > 0;
    case Panel::controllers:
        return middle() > 0 && controllers > 0;
    case Panel::modules:
        return middle() > 0 && controllers < whole;
    default:
        return false;
    }
}

bool Arrangement::shows_all() const noexcept {
    return std::ranges::all_of(panels, [this](Panel panel) { return shows(panel); });
}

Panel Arrangement::first() const noexcept {
    const auto found = std::ranges::find_if(panels, [this](Panel panel) { return shows(panel); });
    return found == panels.end() ? Panel::none : *found;
}

void Arrangement::reveal(Panel panel, const Arrangement& full) noexcept {
    if (shows(panel)) {
        return;
    }
    if (panel == Panel::pattern) {
        pattern = full.pattern;
        timeline = std::min(timeline, whole - pattern);
    } else if (panel == Panel::timeline) {
        timeline = full.timeline;
        pattern = std::min(pattern, whole - timeline);
    } else if (panel == Panel::modules || panel == Panel::controllers) {
        if (middle() == 0) {
            // The others shrink alike. Rounding up keeps them visible.
            const auto left = whole - full.middle();
            timeline = (timeline * left + whole - 1) / whole;
            timeline = pattern == 0 ? timeline : std::min(timeline, left - 1);
            pattern = pattern == 0 ? 0 : left - timeline;
        }
        if (!shows(panel)) {
            controllers = full.controllers;
        }
    }
}

Arrangement arrange(LayoutPreset preset, const Arrangement& full) noexcept {
    constexpr auto whole = Arrangement::whole;
    switch (preset) {
    case LayoutPreset::timeline:
        return {0, whole, full.controllers};
    case LayoutPreset::pattern:
        return {whole, 0, full.controllers};
    case LayoutPreset::modules_and_controllers:
        return {0, 0, full.controllers};
    case LayoutPreset::controllers:
        return {0, 0, whole};
    case LayoutPreset::modules:
        return {0, 0, 0};
    default:
        return full;
    }
}

LayoutPreset preset_of(const Arrangement& arrangement) noexcept {
    constexpr auto count = static_cast<int>(LayoutPreset::count);
    for (int i = 0; i < count; ++i) {
        const auto preset = static_cast<LayoutPreset>(i);
        const auto other = arrange(preset, {});
        if (std::ranges::all_of(panels, [&](Panel panel) {
                return arrangement.shows(panel) == other.shows(panel);
            })) {
            return preset;
        }
    }
    return LayoutPreset::all;
}

LayoutPreset neighbour(LayoutPreset preset, int direction) noexcept {
    constexpr auto count = static_cast<int>(LayoutPreset::count);
    return static_cast<LayoutPreset>((static_cast<int>(preset) + direction + count) % count);
}

std::array<float, 3> distribute(std::array<std::int32_t, 3> shares, float total,
                                float least) noexcept {
    std::array<float, 3> sizes{};
    const auto visible = std::ranges::count_if(shares, [](auto share) { return share > 0; });
    if (visible == 0 || total <= 0) {
        return sizes;
    }
    least = std::floor(std::min(least, total / static_cast<float>(visible)));
    std::array<bool, 3> fixed{};
    float rest = total;
    // Those that would be too small get the least, and the others share what is left.
    for (bool again = true; again;) {
        again = false;
        std::int32_t sum = 0;
        for (std::size_t i = 0; i < shares.size(); ++i) {
            sum += fixed[i] ? 0 : std::max(shares[i], 0);
        }
        for (std::size_t i = 0; i < shares.size() && !again; ++i) {
            if (shares[i] <= 0 || fixed[i]) {
                continue;
            }
            sizes[i] = std::round(rest * static_cast<float>(shares[i]) / static_cast<float>(sum));
            if (sizes[i] < least) {
                sizes[i] = least;
                fixed[i] = true;
                rest -= least;
                again = true;
            }
        }
    }
    // The largest takes the error of rounding.
    std::size_t largest = shares.size();
    for (std::size_t i = 0; i < shares.size(); ++i) {
        if (shares[i] > 0 && (largest == shares.size() || sizes[i] > sizes[largest])) {
            largest = i;
        }
    }
    sizes[largest] += total - (sizes[0] + sizes[1] + sizes[2]);
    return sizes;
}

float snap_divider(float position, float limit, float least) noexcept {
    if (limit < least * 2) { // No room for both.
        return position < limit / 2 ? 0.0F : std::max(limit, 0.0F);
    }
    if (position < least / 2) {
        return 0;
    }
    if (position > limit - least / 2) {
        return limit;
    }
    return std::clamp(position, least, limit - least);
}

std::int32_t divider_share(float position, float end, std::int32_t limit) noexcept {
    if (position <= 0 || limit <= 0) {
        return 0;
    }
    if (position >= end || limit < 2) {
        return limit;
    }
    const auto share = std::lround(position / end * static_cast<float>(limit));
    return std::clamp(static_cast<std::int32_t>(share), 1, limit - 1);
}

} // namespace tracker::app
