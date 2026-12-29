#pragma once

#include <cstddef>

namespace tracker::tests {

/// Number of allocations made by the whole test program so far.
[[nodiscard]] std::size_t allocation_count() noexcept;

/// Those made by the calling thread.
[[nodiscard]] std::size_t thread_allocation_count() noexcept;

} // namespace tracker::tests
