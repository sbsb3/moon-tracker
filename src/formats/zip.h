#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace tracker::formats {

[[nodiscard]] std::uint32_t crc32(std::span<const std::byte> data) noexcept;

/// Limits on hostile archives.
struct ZipLimits {
    static constexpr std::size_t entries = 65534; ///< 65535 would mean ZIP64.
    static constexpr std::uint64_t total_size = std::uint64_t{1} << 30U; ///< Decompressed.
};

struct ZipEntry {
    std::string path;
    std::uint32_t size = 0;
    std::uint32_t crc = 0;
    std::uint16_t flags = 0;
    std::uint16_t method = 0;
    std::span<const std::byte> data; ///< As stored. Points into the archive.
};

struct ZipContents {
    std::vector<ZipEntry> entries; ///< Without folders.
    std::string error;             ///< Not empty if the archive was rejected.
};

/// Lists an archive's files. No two have the same path. The data isn't checked yet.
[[nodiscard]] ZipContents list_zip(std::span<const std::byte> archive);

/// Decompresses a file and checks it. Nullopt if it is damaged, encrypted or compressed with
/// anything but Deflate.
[[nodiscard]] std::optional<std::vector<std::byte>> read_zip_entry(const ZipEntry& entry);

/// Whether a path stays inside the folder where the archive is unpacked, on any system.
[[nodiscard]] bool is_safe_path(std::string_view path) noexcept;

/// Builds an archive in memory, without compression. The same files give the same bytes.
class ZipWriter {
public:
    void add(std::string_view path, std::span<const std::byte> data);

    /// Empty if the archive exceeds the limits of the ZIP format.
    [[nodiscard]] std::vector<std::byte> finish();

private:
    std::vector<std::byte> bytes_;
    std::vector<std::byte> directory_;
    std::size_t entries_ = 0;
    bool too_large_ = false;
};

} // namespace tracker::formats
