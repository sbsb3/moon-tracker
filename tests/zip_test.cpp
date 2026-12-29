#include "formats/inflate.h"
#include "formats/zip.h"

#include <doctest/doctest.h>

#include <array>
#include <format>
#include <ostream> // doctest prints strings with it.
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace tracker::formats;

namespace {

// Compressed with zlib: many numbers with their squares, a text that repeats, and a stored one.
constexpr std::array<int, 300> dynamic_codes{
    93,  147, 75,  110, 5,   33,  12,  4,   175, 194, 17,  240, 15,  6,   205, 105, 34,  37,  139,
    44,  147, 167, 220, 63,  244, 172, 168, 183, 196, 178, 236, 234, 166, 221, 219, 235, 231, 239,
    227, 247, 235, 179, 125, 191, 90,  191, 155, 157, 111, 187, 155, 159, 239, 188, 91,  156, 239,
    117, 183, 68,  255, 184, 91,  157, 5,   175, 187, 141, 179, 16,  187, 99,  98,  228, 158, 113,
    157, 133, 177, 151, 172, 179, 112, 109, 10,  235, 88,  211, 5,   74,  82,  87,  23,  96,  45,
    247, 36,  11,  242, 237, 109, 70,  228, 181, 137, 140, 208, 162, 182, 65,  29,  234, 2,   184,
    95,  154, 5,   244, 112, 109, 92,  212, 43,  15,  65,  159, 162, 119, 208, 103, 170, 139, 86,
    95,  123, 150, 131, 190, 124, 111, 116, 208, 215, 220, 92,  14,  250, 33,  122, 7,   253, 120,
    186, 64,  63,  159, 89,  160, 159, 207, 70,  90,  47,  174, 0,   253, 18,  125, 128, 126, 73,
    99,  208, 251, 46,  43,  130, 230, 119, 57,  22,  116, 223, 100, 108, 20,  191, 82,  10,  98,
    176, 166, 111, 10,  72,  176, 208, 111, 198, 245, 246, 231, 218, 11,  17,  86,  202, 70,  50,
    65,  67,  50,  146, 17,  26,  74,  90,  82,  199, 84,  28,  147, 58,  46,  101, 54,  223, 82,
    164, 96,  39,  99,  212, 165, 35,  153, 35,  211, 137, 36,  131, 228, 93,  243, 160, 195, 163,
    107, 47,  116, 120, 246, 205, 87,  157, 185, 148, 142, 130, 14,  31,  79,  31,  116, 248, 212,
    188, 10,  6,   88,  123, 11,  58,  124, 61,  39,  12,  29,  241, 232, 40,  158, 177, 73,  111,
    205, 183, 244, 107, 30,  47,  34,  228, 95,  241, 36,  82,  62,  255, 3};
constexpr std::array<int, 8> fixed_codes{75, 76, 74, 78, 196, 64, 138, 0};
constexpr std::array<int, 11> stored_block{1, 6, 0, 249, 255, 115, 116, 111, 114, 101, 100};

std::vector<std::byte> to_bytes(std::span<const int> values) {
    std::vector<std::byte> bytes;
    for (const int value : values) {
        bytes.push_back(static_cast<std::byte>(value));
    }
    return bytes;
}

std::vector<std::byte> to_bytes(std::string_view text) {
    const auto bytes = std::as_bytes(std::span(text));
    return {bytes.begin(), bytes.end()};
}

std::string squares() {
    std::string text;
    for (int i = 0; i < 60; ++i) {
        text += std::format("{} squared is {}; ", i, i * i);
    }
    return text;
}

std::vector<std::byte> small_archive() {
    ZipWriter zip;
    zip.add("a.txt", to_bytes("first"));
    zip.add("folder/b.bin", {});
    return zip.finish();
}

} // namespace

TEST_CASE("inflate reads all kinds of blocks") {
    const auto check = [](std::span<const int> data, const std::string& expected) {
        const auto bytes = to_bytes(data);
        CHECK((inflate(bytes, expected.size()) == to_bytes(expected)));
        CHECK_FALSE(inflate(bytes, expected.size() - 1));
        CHECK_FALSE(inflate(bytes, expected.size() + 1));
        for (std::size_t size = 0; size < bytes.size(); ++size) {
            CHECK_FALSE(inflate(std::span(bytes).first(size), expected.size()));
        }
    };
    check(dynamic_codes, squares());
    check(fixed_codes, "abcabcabcabcabcabcabc!");
    check(stored_block, "stored");
}

TEST_CASE("inflate rejects damaged data") {
    CHECK_FALSE(inflate(to_bytes(std::array{0x07}), 0));                // Block type 3.
    CHECK_FALSE(inflate(to_bytes(std::array{0x01, 1, 0, 0, 0, 5}), 1)); // Stored length.
    CHECK_FALSE(
        inflate(to_bytes(std::array{0x03, 0x02, 0x00}), 3)); // Copies from before the start.
    std::mt19937 random(1);
    for (int round = 0; round < 5000; ++round) {
        auto data = to_bytes(dynamic_codes);
        data[random() % data.size()] = static_cast<std::byte>(random() & 0xFFU);
        const auto result = inflate(data, 1000);
        CHECK((!result || result->size() == 1000));
    }
}

TEST_CASE("CRC-32 has the standard check value") {
    CHECK(crc32(to_bytes("123456789")) == 0xCBF43926);
}

TEST_CASE("a ZIP archive survives writing and reading") {
    const auto archive = small_archive();
    const auto contents = list_zip(archive);
    CHECK(contents.error == "");
    REQUIRE(contents.entries.size() == 2);
    CHECK(contents.entries[0].path == "a.txt");
    CHECK((read_zip_entry(contents.entries[0]) == to_bytes("first")));
    CHECK(contents.entries[1].path == "folder/b.bin");
    CHECK((read_zip_entry(contents.entries[1]) == std::vector<std::byte>{}));

    auto with_comment = archive;
    with_comment[with_comment.size() - 2] = std::byte{3};
    with_comment.insert(with_comment.end(), 3, std::byte{'x'});
    CHECK(list_zip(with_comment).entries.size() == 2);
}

TEST_CASE("ZIP archives that can't be trusted are rejected") {
    ZipWriter twice;
    twice.add("a", to_bytes("1"));
    twice.add("a", to_bytes("2"));
    CHECK(list_zip(twice.finish()).error != "");
    CHECK(list_zip({}).error != "");

    const auto archive = small_archive();
    const auto end = archive.size() - 22;
    const auto directory = end - 2 * 46 - 17;
    const auto changed = [&](std::size_t position, int value) {
        auto copy = archive;
        copy[position] = static_cast<std::byte>(value);
        return copy;
    };
    CHECK(list_zip(changed(end + 4, 1)).error != "");           // Several parts.
    CHECK(list_zip(changed(end + 8, 1)).error != "");           // Entries on this part.
    CHECK(list_zip(changed(end + 19, 0x7F)).error != "");       // Directory offset.
    CHECK(list_zip(changed(directory, 0)).error != "");         // Signature.
    CHECK(list_zip(changed(directory + 27, 0x7F)).error != ""); // Uncompressed size.
    CHECK(list_zip(changed(directory + 45, 0x7F)).error != ""); // Position of the file.
    CHECK(list_zip(changed(0, 0)).error != "");                 // Signature of the file.

    // These affect one file only.
    for (const auto& [position, value] :
         {std::pair{directory + 8, 1}, {directory + 10, 12}, {std::size_t{35}, 'F'}}) {
        const auto copy = changed(position, value);
        const auto contents = list_zip(copy);
        REQUIRE(contents.entries.size() == 2);
        CHECK_FALSE(read_zip_entry(contents.entries[0]));
        CHECK(read_zip_entry(contents.entries[1]));
    }
}

TEST_CASE("unsafe paths are recognised") {
    for (const char* path : {"a", "a/b.c", "..a/b..", "\xC3\xA4"}) {
        CHECK(is_safe_path(path));
    }
    for (const char* path : {"", "/a", "a//b", "a/", "..", "a/../b", "./a", "a\\b", "C:a", "a\n"}) {
        CHECK_FALSE(is_safe_path(path));
    }
}
