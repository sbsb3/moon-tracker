#include "engine/signals.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace tracker::engine {

namespace {

constexpr auto relaxed = std::memory_order_relaxed;
constexpr std::size_t min_slots = 64;
constexpr std::uint32_t mask = Signals::kept_frames - 1;
static_assert((Signals::kept_frames & mask) == 0);

} // namespace

Signals::Signals(std::size_t slots)
    : channels_(std::bit_ceil(std::clamp(slots, min_slots, max_slots))) {}

bool Signals::has_room(std::size_t slots) const noexcept {
    return channels_.size() >= std::min(slots, max_slots);
}

void Signals::add(std::size_t slot, const float* left, const float* right,
                  std::uint32_t frames) noexcept {
    if (slot >= channels_.size()) {
        return;
    }
    auto& channel = channels_[slot];
    const auto start = end_.load(relaxed);
    const bool silent = left == nullptr || right == nullptr;
    for (std::uint32_t i = 0; i < frames; ++i) {
        const auto at = (start + i) & mask;
        channel.sound[at].store(silent ? 0.0F : (left[i] + right[i]) / 2, relaxed);
        channel.side[at].store(silent ? 0.0F : (right[i] - left[i]) / 2, relaxed);
    }
    channel.end.store(start + frames, std::memory_order_release);
    if (silent) {
        return;
    }
    const float before = channel.peak.load(relaxed);
    float peak = before;
    for (std::uint32_t i = 0; i < frames; ++i) {
        peak = std::max({peak, std::fabs(left[i]), std::fabs(right[i])});
    }
    if (peak > before) {
        channel.peak.store(peak, relaxed);
    }
}

void Signals::finish(std::uint32_t frames) noexcept {
    end_.store(end_.load(relaxed) + frames, std::memory_order_release);
}

float Signals::take_peak(std::size_t slot) noexcept {
    return slot < channels_.size() ? channels_[slot].peak.exchange(0.0F, relaxed) : 0.0F;
}

std::optional<std::uint32_t> Signals::end_of(std::size_t slot) const noexcept {
    if (slot >= channels_.size()) {
        return std::nullopt;
    }
    // In this order: a module that runs is never behind the finished blocks.
    const auto finished = end_.load(std::memory_order_acquire);
    const auto end = channels_[slot].end.load(std::memory_order_acquire);
    return static_cast<std::int32_t>(end - finished) < 0 ? std::nullopt : std::optional(end);
}

void Signals::read(std::size_t slot, Wave& wave) const noexcept {
    wave.fill(0.0F);
    if (const auto end = end_of(slot)) {
        // Always the same frames, so that the picture doesn't tremble.
        const auto last = (*end + frames_per_point - 1) / frames_per_point;
        for (std::uint32_t i = 0; i < points; ++i) {
            const auto frame = (last - static_cast<std::uint32_t>(points) + i) * frames_per_point;
            wave[i] = channels_[slot].sound[frame & mask].load(relaxed);
        }
    }
}

void Signals::read(std::size_t slot, Sound& sound) const noexcept {
    copy(slot, &Channel::sound, sound);
}

void Signals::read_side(std::size_t slot, Sound& side) const noexcept {
    copy(slot, &Channel::side, side);
}

void Signals::copy(std::size_t slot, std::array<std::atomic<float>, kept_frames> Channel::* from,
                   Sound& to) const noexcept {
    to.fill(0.0F);
    if (const auto end = end_of(slot)) {
        for (std::uint32_t i = 0; i < kept_frames; ++i) {
            to[i] = (channels_[slot].*from)[(*end + i) & mask].load(relaxed);
        }
    }
}

} // namespace tracker::engine
