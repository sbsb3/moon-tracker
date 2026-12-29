#include "formats/zip.h"

#include "formats/byte_reader.h"
#include "formats/inflate.h"
#include "formats/json.h"

#include <algorithm>
#include <array>
#include <set>
#include <utility>

namespace tracker::formats {
namespace {

constexpr std::uint32_t local_signature = 0x04034B50;
constexpr std::uint32_t directory_signature = 0x02014B50;
constexpr std::uint32_t end_signature = 0x06054B50;
constexpr std::size_t end_size = 22;
constexpr std::uint16_t encrypted_flag = 1;
constexpr std::uint16_t utf8_flag = 1U << 11U;
constexpr std::uint16_t stored = 0;
constexpr std::uint16_t deflated = 8;

constexpr auto crc_table = [] {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < table.size(); ++i) {
        std::uint32_t value = i;
        for (int bit = 0; bit < 8; ++bit) {
            value = (value & 1U) != 0 ? value >> 1U ^ 0xEDB88320U : value >> 1U;
        }
        table[i] = value;
    }
    return table;
}();

void put_u16(std::vector<std::byte>& out, std::uint32_t value) {
    out.push_back(static_cast<std::byte>(value & 0xFFU));
    out.push_back(static_cast<std::byte>(value >> 8U & 0xFFU));
}

void put_u32(std::vector<std::byte>& out, std::uint32_t value) {
    put_u16(out, value & 0xFFFFU);
    put_u16(out, value >> 16U);
}

void put_text(std::vector<std::byte>& out, std::string_view text) {
    const auto bytes = std::as_bytes(std::span(text));
    out.insert(out.end(), bytes.begin(), bytes.end());
}

struct Directory {
    std::span<const std::byte> bytes;
    std::size_t entries = 0;
};

/// Finds the central directory from the record at the end, which a comment may follow.
std::optional<Directory> find_directory(std::span<const std::byte> archive, std::string& error) {
    error = "not a ZIP archive, or cut short";
    if (archive.size() < end_size) {
        return std::nullopt;
    }
    const auto last = archive.size() - end_size;
    const auto first = last - std::min<std::size_t>(last, 0xFFFF);
    for (auto position = last + 1; position-- > first;) {
        ByteReader reader(archive.subspan(position));
        if (*reader.read_u32() != end_signature) {
            continue;
        }
        const auto disk = *reader.read_u16();
        const auto directory_disk = *reader.read_u16();
        const auto disk_entries = *reader.read_u16();
        const auto entries = *reader.read_u16();
        const auto size = *reader.read_u32();
        const auto offset = *reader.read_u32();
        const auto comment = *reader.read_u16();
        if (comment != reader.remaining()) {
            continue;
        }
        if (entries > ZipLimits::entries || size == 0xFFFFFFFF || offset == 0xFFFFFFFF) {
            error = "ZIP64 archives aren't supported";
            return std::nullopt;
        }
        if (disk != 0 || directory_disk != 0 || disk_entries != entries) {
            error = "ZIP archives in several parts aren't supported";
            return std::nullopt;
        }
        if (offset > position || size > position - offset) {
            error = "damaged ZIP directory";
            return std::nullopt;
        }
        return Directory{archive.subspan(offset, size), entries};
    }
    return std::nullopt;
}

/// The data of a file, after its local header.
std::optional<std::span<const std::byte>> find_data(std::span<const std::byte> archive,
                                                    std::uint32_t offset, std::uint32_t size) {
    if (offset > archive.size()) {
        return std::nullopt;
    }
    ByteReader reader(archive.subspan(offset));
    // Everything between the signature and the two lengths is in the directory too.
    if (reader.read_u32() != local_signature || !reader.read_bytes(22)) {
        return std::nullopt;
    }
    const auto name_size = reader.read_u16();
    const auto extra_size = reader.read_u16();
    if (!name_size || !extra_size || !reader.read_bytes(std::size_t{*name_size} + *extra_size)) {
        return std::nullopt;
    }
    return reader.read_bytes(size);
}

} // namespace

std::uint32_t crc32(std::span<const std::byte> data) noexcept {
    std::uint32_t crc = 0xFFFFFFFF;
    for (const auto byte : data) {
        crc = crc >> 8U ^ crc_table[(crc ^ std::to_integer<std::uint32_t>(byte)) & 0xFFU];
    }
    return ~crc;
}

ZipContents list_zip(std::span<const std::byte> archive) {
    ZipContents result;
    const auto directory = find_directory(archive, result.error);
    if (!directory) {
        return result;
    }
    const auto damaged = [] { return ZipContents{{}, "damaged ZIP directory"}; };
    ByteReader reader(directory->bytes);
    std::set<std::string> paths;
    std::uint64_t total = 0;
    for (std::size_t i = 0; i < directory->entries; ++i) {
        const auto header = reader.read_bytes(46);
        if (!header) {
            return damaged();
        }
        ByteReader fields(*header);
        ZipEntry entry;
        const auto signature = *fields.read_u32();
        static_cast<void>(fields.read_u32()); // Versions.
        entry.flags = *fields.read_u16();
        entry.method = *fields.read_u16();
        static_cast<void>(fields.read_u32()); // Time and date.
        entry.crc = *fields.read_u32();
        const auto stored_size = *fields.read_u32();
        entry.size = *fields.read_u32();
        const auto name_size = *fields.read_u16();
        const auto extra_size = *fields.read_u16();
        const auto comment_size = *fields.read_u16();
        static_cast<void>(fields.read_bytes(8)); // Disk number and attributes.
        const auto offset = *fields.read_u32();
        const auto name = reader.read_bytes(name_size);
        if (signature != directory_signature || !name ||
            !reader.read_bytes(std::size_t{extra_size} + comment_size)) {
            return damaged();
        }
        for (const auto byte : *name) {
            entry.path.push_back(static_cast<char>(std::to_integer<unsigned char>(byte)));
        }
        if (entry.path.ends_with('/')) {
            continue; // A folder.
        }
        if (!paths.insert(entry.path).second) {
            return {{}, "two files with the same path in the ZIP archive"};
        }
        total += entry.size;
        if (total > ZipLimits::total_size) {
            return {{}, "the ZIP archive's contents are too large"};
        }
        const auto data = find_data(archive, offset, stored_size);
        if (!data) {
            return damaged();
        }
        entry.data = *data;
        result.entries.push_back(std::move(entry));
    }
    result.error.clear();
    return result;
}

std::optional<std::vector<std::byte>> read_zip_entry(const ZipEntry& entry) {
    std::optional<std::vector<std::byte>> bytes;
    if ((entry.flags & encrypted_flag) != 0) {
        return std::nullopt;
    }
    if (entry.method == stored && entry.data.size() == entry.size) {
        bytes.emplace(entry.data.begin(), entry.data.end());
    } else if (entry.method == deflated) {
        bytes = inflate(entry.data, entry.size);
    }
    return bytes && crc32(*bytes) == entry.crc ? std::move(bytes) : std::nullopt;
}

bool is_safe_path(std::string_view path) noexcept {
    if (path.empty() || path.front() == '/') {
        return false;
    }
    // A backslash separates folders on Windows, and a colon follows a drive's letter.
    if (std::ranges::any_of(path, [](char c) {
            return c == '\\' || c == ':' || static_cast<unsigned char>(c) < 0x20;
        })) {
        return false;
    }
    while (true) {
        const auto end = path.find('/');
        const auto part = path.substr(0, end);
        if (part.empty() || part == "." || part == "..") {
            return false;
        }
        if (end == std::string_view::npos) {
            return true;
        }
        path.remove_prefix(end + 1);
    }
}

void ZipWriter::add(std::string_view path, std::span<const std::byte> data) {
    constexpr std::uint64_t max_size = 0xFFFFFFFE;
    if (++entries_ > ZipLimits::entries || path.size() > 0xFFFF ||
        std::uint64_t{bytes_.size()} + data.size() + directory_.size() + 2 * path.size() + 256 >
            max_size) {
        too_large_ = true;
        return;
    }
    const auto offset = static_cast<std::uint32_t>(bytes_.size());
    const auto size = static_cast<std::uint32_t>(data.size());
    // The two headers share these fields.
    std::vector<std::byte> fields;
    put_u16(fields, 20); // Version 2.0 is enough to read it.
    put_u16(fields, is_utf8(path) ? utf8_flag : 0U);
    put_u16(fields, stored);
    put_u16(fields, 0);    // Midnight
    put_u16(fields, 0x21); // on 1 January 1980, so that equal projects give equal files.
    put_u32(fields, crc32(data));
    put_u32(fields, size);
    put_u32(fields, size);
    put_u16(fields, static_cast<std::uint32_t>(path.size()));
    put_u16(fields, 0); // Extra data.

    put_u32(bytes_, local_signature);
    bytes_.insert(bytes_.end(), fields.begin(), fields.end());
    put_text(bytes_, path);
    bytes_.insert(bytes_.end(), data.begin(), data.end());

    put_u32(directory_, directory_signature);
    put_u16(directory_, 20);
    directory_.insert(directory_.end(), fields.begin(), fields.end());
    put_u16(directory_, 0); // Comment,
    put_u16(directory_, 0); // disk
    put_u16(directory_, 0); // and attributes.
    put_u32(directory_, 0);
    put_u32(directory_, offset);
    put_text(directory_, path);
}

std::vector<std::byte> ZipWriter::finish() {
    if (too_large_) {
        return {};
    }
    const auto offset = static_cast<std::uint32_t>(bytes_.size());
    bytes_.insert(bytes_.end(), directory_.begin(), directory_.end());
    put_u32(bytes_, end_signature);
    put_u32(bytes_, 0); // Disk numbers.
    put_u16(bytes_, static_cast<std::uint32_t>(entries_));
    put_u16(bytes_, static_cast<std::uint32_t>(entries_));
    put_u32(bytes_, static_cast<std::uint32_t>(directory_.size()));
    put_u32(bytes_, offset);
    put_u16(bytes_, 0); // Comment.
    return std::move(bytes_);
}

} // namespace tracker::formats
