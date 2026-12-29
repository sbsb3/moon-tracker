#include "formats/aiff_reader.h"

#include <doctest/doctest.h>

#include <bit>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <ostream> // doctest prints strings with it.
#include <span>
#include <string>
#include <vector>

using namespace tracker;
using formats::read_aiff;

namespace {

using Bytes = std::vector<std::byte>;
using List = std::vector<float>;

void append(Bytes& bytes, const std::string& text) {
    for (const char c : text) {
        bytes.push_back(static_cast<std::byte>(c));
    }
}
/// With the highest byte first.
void append(Bytes& bytes, std::uint64_t value, std::size_t size) {
    while (size-- > 0) {
        bytes.push_back(static_cast<std::byte>(value >> (8 * size)));
    }
}

Bytes values(std::initializer_list<std::uint64_t> list, std::size_t size) {
    Bytes bytes;
    for (const auto value : list) {
        append(bytes, value, size);
    }
    return bytes;
}

struct File {
    std::string compression{}; ///< Empty for the older kind of file.
    std::uint32_t channels = 1;
    std::uint32_t frames = 3;
    std::uint32_t bits = 16;
    std::uint32_t exponent = 0x400D; ///< 22050 Hz.
    std::uint64_t mantissa = 0xAC44'0000'0000'0000;
    std::uint32_t offset = 0;
    bool sound_first = false;
};

Bytes aiff(const File& file, const Bytes& sound) {
    Bytes common;
    append(common, "COMM");
    append(common, file.compression.empty() ? 18 : 24, 4);
    append(common, file.channels, 2);
    append(common, file.frames, 4);
    append(common, file.bits, 2);
    append(common, file.exponent, 2);
    append(common, file.mantissa, 8);
    if (!file.compression.empty()) {
        append(common, file.compression);
        append(common, 0, 2);
    }
    Bytes data;
    append(data, "SSND");
    append(data, 8 + sound.size(), 4);
    append(data, file.offset, 4);
    append(data, 0, 4);
    data.insert(data.end(), sound.begin(), sound.end());
    if (sound.size() % 2 != 0) {
        append(data, 0, 1);
    }

    Bytes bytes;
    append(bytes, "FORM");
    append(bytes, 0, 4); // Wrong, as in many files.
    append(bytes, file.compression.empty() ? "AIFF" : "AIFC");
    append(bytes, "NAME");
    append(bytes, 3, 4); // Odd, so a padding byte follows.
    append(bytes, "abc!");
    const auto& first = file.sound_first ? data : common;
    const auto& second = file.sound_first ? common : data;
    bytes.insert(bytes.end(), first.begin(), first.end());
    bytes.insert(bytes.end(), second.begin(), second.end());
    return bytes;
}

} // namespace

TEST_CASE("AIFF integers of every size become floats") {
    const auto read = [](std::uint32_t bits, std::initializer_list<std::uint64_t> list) {
        const auto result = read_aiff(aiff({.bits = bits}, values(list, (bits + 7) / 8)));
        REQUIRE(result.value);
        CHECK(result.value->sample_rate == 22050);
        CHECK(result.value->channels == 1);
        CHECK(result.value->fits_16_bits == (bits <= 16));
        return result.value->values;
    };
    const List expected{-1, 0, 0.5F};
    CHECK(read(8, {0x80, 0, 0x40}) == expected);
    CHECK(read(12, {0x8000, 0, 0x4000}) == expected); // Fills 16 bits from the top.
    CHECK(read(16, {0x8000, 0, 0x4000}) == expected);
    CHECK(read(24, {0x800000, 0, 0x400000}) == expected);
    CHECK(read(32, {0x80000000, 0, 0x40000000}) == expected);
}

TEST_CASE("AIFF-C files without real compression are read") {
    const auto read = [](const std::string& type, std::uint32_t bits, const Bytes& sound) {
        const auto result = read_aiff(aiff({.compression = type, .bits = bits}, sound));
        REQUIRE(result.value);
        return result.value->values;
    };
    const List expected{-1, 0, 0.5F};
    CHECK(read("NONE", 16, values({0x8000, 0, 0x4000}, 2)) == expected);
    CHECK(read("twos", 16, values({0x8000, 0, 0x4000}, 2)) == expected);
    CHECK(read("sowt", 16, values({0x0080, 0, 0x0040}, 2)) == expected);
    CHECK(read("raw ", 8, values({0, 0x80, 0xC0}, 1)) == expected);
    const auto floats =
        values({std::bit_cast<std::uint32_t>(-1.0F), 0, std::bit_cast<std::uint32_t>(0.5F)}, 4);
    CHECK(read("fl32", 32, floats) == expected);
    CHECK(read("FL32", 16, floats) == expected); // Some files give the wrong size.
    CHECK(read("fl64", 64,
               values({std::bit_cast<std::uint64_t>(-1.0), 0, std::bit_cast<std::uint64_t>(0.5)},
                      8)) == expected);
    const auto infinite = std::bit_cast<std::uint32_t>(std::numeric_limits<float>::infinity());
    CHECK(read("fl32", 32, values({infinite}, 4)) == List{0});
    CHECK_FALSE(read_aiff(aiff({.compression = "ima4"}, values({1, 2, 3}, 2))).value);
}

TEST_CASE("the parts of an AIFF file can have any order and more channels") {
    const auto sound = values({0x4000, 0xC000, 1, 0, 0x4000, 1}, 2);
    for (const bool sound_first : {false, true}) {
        const auto result =
            read_aiff(aiff({.channels = 3, .frames = 2, .sound_first = sound_first}, sound));
        REQUIRE(result.value);
        CHECK(result.value->channels == 2);
        CHECK(result.value->values == List{0.5F, -0.5F, 0, 0.5F});
    }
    // The sound begins later, and ends before the chunk does.
    const auto later = read_aiff(aiff({.frames = 2, .offset = 4}, sound));
    REQUIRE(later.value);
    CHECK(later.value->values == List{1 / 32768.0F, 0});
}

TEST_CASE("damaged AIFF files are cut or rejected") {
    const auto sound = values({1, 2, 3, 4}, 2);
    const auto good = aiff({.channels = 2, .frames = 2}, sound);
    // Cut anywhere, a file gives fewer frames or an error.
    for (std::size_t size = 0; size < good.size(); ++size) {
        const auto result = read_aiff(std::span(good).first(size));
        CHECK(result.value.has_value() == result.error.empty());
        CHECK((!result.value || result.value->frames() == 1));
    }
    for (const auto& bad :
         {File{.channels = 0}, File{.channels = 0xFFFF}, File{.frames = 0}, File{.bits = 0},
          File{.bits = 33}, File{.bits = 0xFFFF}, File{.compression = "raw ", .bits = 16},
          File{.exponent = 0}, File{.exponent = 0x7FFF}, File{.exponent = 0xC00D},
          File{.mantissa = 0}, File{.offset = 8}, File{.offset = 0xFFFFFFFF}}) {
        const auto result = read_aiff(aiff(bad, sound));
        CHECK_FALSE(result.value);
        CHECK_FALSE(result.error.empty());
    }
    // It has as many frames as there are.
    const auto many = read_aiff(aiff({.frames = 0xFFFFFFFF}, sound));
    REQUIRE(many.value);
    CHECK(many.value->frames() == 4);
}

TEST_CASE("sound files are told apart by their contents") {
    CHECK(formats::read_sound(aiff({}, values({1, 2, 3}, 2))).value);
    Bytes other;
    CHECK_FALSE(formats::read_sound(other).error.empty());
    append(other, "RIFF");
    CHECK(formats::read_sound(other).error == "this isn't a WAV file");
    other.clear();
    append(other, "OggS and more");
    CHECK(formats::is_known_sound(other));
    CHECK(formats::read_sound(other).error == "the OGG file has no Vorbis sound");
    other.clear();
    append(other, "ID3 and more");
    CHECK(formats::read_sound(other).error == "the MP3 file has no sound");
    other.clear();
    append(other, "Something else");
    CHECK_FALSE(formats::is_known_sound(other));
    CHECK(formats::read_sound(other).error == "this is no WAV, AIFF, FLAC, OGG or MP3 file");
}
