#pragma once

#include <filesystem>
#include <format>
#include <iterator>
#include <random>
#include <system_error>

namespace tracker::tests {

/// A new folder that disappears with everything in it.
class TemporaryFolder {
public:
    TemporaryFolder() {
        std::random_device random;
        do {
            path = std::filesystem::temp_directory_path() /
                   std::format("tracker-test-{:08x}", random());
        } while (!std::filesystem::create_directory(path));
    }
    ~TemporaryFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    TemporaryFolder(const TemporaryFolder&) = delete;
    TemporaryFolder& operator=(const TemporaryFolder&) = delete;

    [[nodiscard]] auto count() const {
        return std::distance(std::filesystem::directory_iterator(path),
                             std::filesystem::directory_iterator());
    }

    std::filesystem::path path;
};

} // namespace tracker::tests
