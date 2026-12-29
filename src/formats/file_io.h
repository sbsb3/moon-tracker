#pragma once

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace tracker::formats {

struct FileContents {
    std::vector<std::byte> bytes;
    std::string error; ///< Not empty if the file couldn't be read.
};

/// Reads a whole file of up to 1 GiB.
[[nodiscard]] FileContents read_file(const std::filesystem::path& path);

/// Creates or replaces a file so that a crash or a full disk leaves either the old contents or
/// the new ones: it writes a temporary file in the same folder, then renames it. Returns an error,
/// or nothing. After a crash, a file named "<name>.<number>.tmp" can be left over.
[[nodiscard]] std::string replace_file(const std::filesystem::path& path,
                                       std::span<const std::byte> bytes);

} // namespace tracker::formats
