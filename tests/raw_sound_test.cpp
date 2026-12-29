#include "formats/sound.h"

#include <doctest/doctest.h>

#include <cstddef>
#include <initializer_list>
#include <ostream> // doctest prints strings with it.
#include <vector>

using namespace tracker;
using formats::RawFormat;
using formats::read_raw_sound;

namespace {

std::vector<std::byte> bytes(std::initializer_list<int> values) {
    std::vector<std::byte> result;
    for (const int value : values) {
        result.push_back(static_cast<std::byte>(value));
    }
    return result;
}

using List = std::vector<float>;

List values(std::initializer_list<int> file, const RawFormat& format) {
    const auto result = read_raw_sound(bytes(file), format);
    REQUIRE(result.value);
    return result.value->values;
}

} // namespace

TEST_CASE("raw data is read in any format") {
    CHECK((values({0, 0x40, 0x80, 0xFF}, {.encoding = {1}}) == List{0, 0.5F, -1, -1 / 128.0F}));
    CHECK((values({0, 0x40, 0x80, 0xC0}, {.encoding = {1, false, false, true}}) ==
           List{-1, -0.5F, 0, 0.5F}));
    CHECK((values({0, 0x40, 0, 0x80}, {.encoding = {2}}) == List{0.5F, -1}));
    CHECK((values({0x40, 0, 0x80, 0}, {.encoding = {2, false, true}}) == List{0.5F, -1}));
    CHECK((values({0, 0x80, 0, 0xC0}, {.encoding = {2, false, false, true}}) == List{0, 0.5F}));
    CHECK((values({0, 0, 0x40}, {.encoding = {3}}) == List{0.5F}));
    CHECK((values({0, 0, 0, 0xC0}, {.encoding = {4}}) == List{-0.5F}));
    CHECK((values({0, 0, 0, 0x3F}, {.encoding = {4, true}}) == List{0.5F}));
    CHECK((values({0x3F, 0xE0, 0, 0, 0, 0, 0, 0}, {.encoding = {8, true, true}}) == List{0.5F}));
}

TEST_CASE("raw data has channels, a rate and a part that is left out") {
    RawFormat format{{1}, 3, 8000, 2};
    const auto result = read_raw_sound(bytes({9, 9, 0x40, 0x20, 1, 0x10, 8, 1, 5}), format);
    REQUIRE(result.value);
    CHECK(result.value->channels == 2);
    CHECK(result.value->sample_rate == 8000);
    CHECK(result.value->fits_16_bits);
    CHECK((result.value->values == List{0.5F, 0.25F, 0.125F, 0.0625F}));

    format.skipped_bytes = 100;
    CHECK(read_raw_sound(bytes({1, 2, 3}), format).error == "there is no whole frame in the file");
    CHECK(read_raw_sound({}, {}).error == "there is no whole frame in the file");
    for (const auto& wrong :
         {RawFormat{{0}}, RawFormat{{5}}, RawFormat{{2, true}}, RawFormat{{2}, 0},
          RawFormat{{2}, 65}, RawFormat{{2}, 1, 0}, RawFormat{{2}, 1, 1'000'001}}) {
        CHECK(read_raw_sound(bytes({1, 2, 3, 4}), wrong).error == "this format isn't supported");
    }
}
