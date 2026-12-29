// libFuzzer target for theme files: whatever can be read must stay the same when it is written.

#include "app/theme.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace tracker::app;
    const auto read = read_theme({reinterpret_cast<const char*>(data), size});
    if (!read.theme) {
        if (read.error.empty()) {
            std::abort();
        }
        return 0;
    }
    const auto again = read_theme(write_theme(read.base, *read.theme));
    if (again.base != read.base || again.theme != read.theme) {
        std::abort();
    }
    return 0;
}
