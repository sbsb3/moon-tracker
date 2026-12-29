#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace tracker::engine {

/// The latest sound of each module, for a level meter and for pictures of it.
///
/// The audio thread adds to it, and one other thread reads it at the same time. Nothing waits, so
/// what is read can have a part that is newer than the rest.
class Signals {
public:
    static constexpr std::size_t kept_frames = 2048; ///< Of each module. A power of two.
    static constexpr std::size_t points = 256;       ///< Of a wave.
    static constexpr std::uint32_t frames_per_point = 4;
    static constexpr std::size_t max_slots = 4096; ///< Modules beyond that stay silent.

    using Wave = std::array<float, points>;
    using Sound = std::array<float, kept_frames>;

    /// Has room for at least this many module slots, up to the limit.
    explicit Signals(std::size_t slots);
    [[nodiscard]] bool has_room(std::size_t slots) const noexcept;

    // For the audio thread. A block is added for every module that runs, and then finished.

    /// Null pointers mean silence.
    void add(std::size_t slot, const float* left, const float* right,
             std::uint32_t frames) noexcept;
    void finish(std::uint32_t frames) noexcept;

    // For the reader.

    /// The highest absolute value since the last call.
    [[nodiscard]] float take_peak(std::size_t slot) noexcept;
    /// Both channels mixed, the oldest point first. Zeros if the module doesn't run.
    void read(std::size_t slot, Wave& wave) const noexcept;
    /// The same with every frame, and more of them.
    void read(std::size_t slot, Sound& sound) const noexcept;
    /// Half of what the right channel has more than the left one, for the same frames.
    void read_side(std::size_t slot, Sound& side) const noexcept;

private:
    static_assert(std::atomic<float>::is_always_lock_free);
    static_assert(std::atomic<std::uint32_t>::is_always_lock_free);

    struct Channel {
        std::atomic<float> peak{0.0F};
        /// Number of frames until the end of the last block. It wraps around.
        std::atomic<std::uint32_t> end{0};
        std::array<std::atomic<float>, kept_frames> sound{}; ///< Both channels mixed.
        std::array<std::atomic<float>, kept_frames> side{};  ///< Half of their difference.
    };

    static_assert(points * frames_per_point <= kept_frames);

    /// The end of a module's sound, or nothing if the module doesn't run.
    [[nodiscard]] std::optional<std::uint32_t> end_of(std::size_t slot) const noexcept;

    void copy(std::size_t slot, std::array<std::atomic<float>, kept_frames> Channel::* from,
              Sound& to) const noexcept;

    std::vector<Channel> channels_;     ///< By module slot.
    std::atomic<std::uint32_t> end_{0}; ///< The same as in the channels, for finished blocks.
};

} // namespace tracker::engine
