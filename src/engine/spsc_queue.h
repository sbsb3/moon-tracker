#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <type_traits>

namespace tracker::engine {

/// A queue between two threads: one only pushes and the other only pops. Never locks, waits or
/// allocates.
template <typename T, std::size_t Capacity> class SpscQueue {
    static_assert(Capacity > 0 && (Capacity & (Capacity - 1)) == 0, "must be a power of two");
    static_assert(std::is_trivially_copyable_v<T>);
    static_assert(std::atomic<std::size_t>::is_always_lock_free);

public:
    /// False if the queue is full.
    [[nodiscard]] bool push(const T& item) noexcept {
        const auto tail = tail_.load(std::memory_order_relaxed);
        if (tail - head_.load(std::memory_order_acquire) == Capacity) {
            return false;
        }
        items_[tail & (Capacity - 1)] = item;
        tail_.store(tail + 1, std::memory_order_release);
        return true;
    }

    /// False if the queue is empty.
    [[nodiscard]] bool pop(T& item) noexcept {
        const auto head = head_.load(std::memory_order_relaxed);
        if (head == tail_.load(std::memory_order_acquire)) {
            return false;
        }
        item = items_[head & (Capacity - 1)];
        head_.store(head + 1, std::memory_order_release);
        return true;
    }

    /// Items waiting. The other thread may change it at any time, but only in one direction: the
    /// producer sees at most this many and the consumer at least.
    [[nodiscard]] std::size_t size() const noexcept {
        const auto head = head_.load(std::memory_order_acquire);
        return tail_.load(std::memory_order_acquire) - head;
    }

private:
    static constexpr std::size_t cache_line = 64;

    std::array<T, Capacity> items_{};
    // Apart from each other, so that the threads don't slow each other down.
    alignas(cache_line) std::atomic<std::size_t> head_{0};
    alignas(cache_line) std::atomic<std::size_t> tail_{0};
};

} // namespace tracker::engine
