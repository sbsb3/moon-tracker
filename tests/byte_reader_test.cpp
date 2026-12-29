#include "formats/byte_reader.h"

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

using tracker::formats::ByteReader;

namespace {

constexpr std::array<std::byte, 7> sample{std::byte{0xF1}, std::byte{0x02}, std::byte{0x83},
                                          std::byte{0x04}, std::byte{0x05}, std::byte{0x06},
                                          std::byte{0x87}};

} // namespace

TEST_CASE("integers are little-endian") {
    ByteReader reader(sample);
    CHECK(reader.read_u8() == std::uint8_t{0xF1});
    CHECK(reader.read_u16() == std::uint16_t{0x8302});
    CHECK(reader.read_u32() == std::uint32_t{0x87060504});
    CHECK(reader.remaining() == 0);
}

TEST_CASE("a failed read leaves the position unchanged") {
    ByteReader reader(sample);
    REQUIRE(reader.read_bytes(6));
    CHECK_FALSE(reader.read_u32());
    CHECK_FALSE(reader.read_u16());
    CHECK(reader.position() == 6);
    CHECK(reader.read_u8() == std::uint8_t{0x87});
    CHECK_FALSE(reader.read_u8());
}

TEST_CASE("a huge size does not overflow the bounds check") {
    ByteReader reader(sample);
    REQUIRE(reader.read_u8());
    CHECK_FALSE(reader.read_bytes(std::numeric_limits<std::size_t>::max()));
    CHECK(reader.position() == 1);
}

TEST_CASE("empty input") {
    ByteReader reader({});
    CHECK_FALSE(reader.read_u8());
    const auto nothing = reader.read_bytes(0);
    REQUIRE(nothing);
    CHECK(nothing->empty());
}
