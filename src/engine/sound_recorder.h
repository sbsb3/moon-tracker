#pragma once

#include "engine/spsc_queue.h"
#include "modules/module.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace tracker::engine {

/// Carries the sound that modules record from the audio thread to the control thread.
class SoundRecorder {
public:
    /// Part of a take, which is what a module records from its start to its end.
    struct Piece {
        enum class Type : std::uint8_t { begin, sound, end };

        Type type = Type::begin;
        std::uint32_t take = 0;   ///< Tells takes apart. Never 0.
        std::uint32_t module = 0; ///< Slot. Only for `begin`, like the next one.
        modules::SoundFormat format{};
        std::uint32_t values = 0; ///< Only for `sound`.
    };

    SoundRecorder() : sound_(capacity) {}

    // For the audio thread.

    /// Returns the number of the new take.
    std::uint32_t begin(std::uint32_t module, const modules::SoundFormat& format) noexcept;
    /// See modules::SoundOutput::add(). All of it is lost if there is no room.
    void add(std::uint32_t take, const float* left, const float* right, std::uint32_t frames,
             std::uint32_t stride) noexcept;
    void end(std::uint32_t take) noexcept;

    // For the control thread.

    /// The next piece, in order. `sound` becomes its values, interleaved if it is stereo. False if
    /// there is nothing more.
    [[nodiscard]] bool pop(Piece& piece, std::vector<float>& sound);
    /// How many frames had no room since the last call, because nobody fetched others in time.
    [[nodiscard]] std::uint32_t take_lost() noexcept {
        return lost_.exchange(0, std::memory_order_relaxed);
    }

private:
    /// More than five seconds in stereo at 48000 Hz. A power of two.
    static constexpr std::size_t capacity = std::size_t{1} << 19U;
    static constexpr std::size_t max_pieces = 4096;
    /// Pieces without sound can use these alone, so that no take is without its end.
    static constexpr std::size_t reserved_pieces = 256;

    SpscQueue<Piece, max_pieces> pieces_;
    /// The values, which wrap around. What a piece describes is there before the piece is.
    std::vector<float> sound_;
    std::size_t written_ = 0;             ///< For the audio thread.
    std::atomic<std::size_t> fetched_{0}; ///< From the control thread to the audio thread.
    std::atomic<std::uint32_t> lost_{0};
    std::uint32_t last_take_ = 0; ///< For the audio thread.
};

} // namespace tracker::engine
