#include "formats/ogg_reader.h"

#include "formats/file_io.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <numbers>
#include <ostream> // doctest prints strings with it.
#include <random>
#include <span>
#include <string>
#include <vector>

using namespace tracker;
using formats::read_ogg;

namespace {

using Bytes = std::vector<std::byte>;

/// Made with FFmpeg and libvorbis from sine waves.
Bytes load(const char* name) {
    auto file = formats::read_file(std::filesystem::path(TRACKER_TEST_DATA) / name);
    REQUIRE(file.error.empty());
    return file.bytes;
}

double sine(std::size_t frame, double frequency) {
    return 0.5 * std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(frame) / 44100);
}

/// The length of the page that begins here.
std::size_t page_size(std::span<const std::byte> bytes) {
    const auto count = std::to_integer<std::size_t>(bytes[26]);
    std::size_t size = 27 + count;
    for (const auto part : bytes.subspan(27, count)) {
        size += std::to_integer<std::size_t>(part);
    }
    return size;
}

/// Makes the checksum of each page right again, as far as there are pages.
void sign(Bytes& file) {
    for (std::size_t start = 0; start + 27 <= file.size();) {
        const auto rest = std::span(file).subspan(start);
        if (rest.size() < 27 + std::to_integer<std::size_t>(rest[26]) ||
            rest.size() < page_size(rest)) {
            return;
        }
        const auto page = rest.first(page_size(rest));
        std::ranges::fill(page.subspan(22, 4), std::byte{0});
        std::uint32_t value = 0;
        for (const auto byte : page) {
            value ^= std::to_integer<std::uint32_t>(byte) << 24;
            for (int bit = 0; bit < 8; ++bit) {
                value = value << 1 ^ ((value >> 31) != 0 ? 0x04C11DB7U : 0U);
            }
        }
        for (std::size_t i = 0; i < 4; ++i) {
            page[22 + i] = static_cast<std::byte>(value >> (8 * i) & 0xFF);
        }
        start += page.size();
    }
}

} // namespace

TEST_CASE("an OGG file sounds like what it was made from") {
    // The second channel begins and ends suddenly, so the file has blocks of both sizes.
    const auto result = read_ogg(load("tones.ogg"));
    REQUIRE(result.value);
    CHECK(result.value->sample_rate == 44100);
    CHECK(result.value->channels == 2);
    CHECK_FALSE(result.value->fits_16_bits);
    REQUIRE(result.value->frames() == 13230);
    double error = 0;
    double energy = 0;
    for (std::size_t i = 0; i < result.value->frames(); ++i) {
        const double left = sine(i, 441);
        const double right = i % 4410 < 882 ? sine(i, 1470) : 0.0;
        error += std::pow(result.value->values[2 * i] - left, 2) +
                 std::pow(result.value->values[2 * i + 1] - right, 2);
        energy += left * left + right * right;
    }
    // This is the loss of the encoder. Our values differ from those of FFmpeg's decoder by less
    // than 1e-6.
    CHECK(10 * std::log10(energy / error) > 33.0);
}

TEST_CASE("the left and right channel of an OGG file with six channels are kept") {
    const auto result = read_ogg(load("surround.ogg"));
    REQUIRE(result.value);
    CHECK(result.value->channels == 2);
    REQUIRE(result.value->frames() == 4410);
    double error = 0;
    double energy = 0;
    for (std::size_t i = 0; i < 4410; ++i) {
        const double left = sine(i, 441);
        const double right = sine(i, 1470);
        error += std::pow(result.value->values[2 * i] - left, 2) +
                 std::pow(result.value->values[2 * i + 1] - right, 2);
        energy += left * left + right * right;
    }
    // The centre, which comes second in the file, has another frequency.
    CHECK(10 * std::log10(energy / error) > 15.0);
}

TEST_CASE("an OGG file can end early and have other data behind it") {
    const auto file = load("tones.ogg");
    const auto whole = read_ogg(file);
    REQUIRE(whole.value);

    // Without its last page, the sound is a bit shorter, but the same.
    std::size_t last = 0;
    for (std::size_t i = 0; i < file.size(); i += page_size(std::span(file).subspan(i))) {
        last = i;
    }
    auto longer = file;
    longer.resize(file.size() + 100, std::byte{7});
    const auto same = read_ogg(longer);
    REQUIRE(same.value);
    CHECK((same.value->values == whole.value->values));

    // Of a file with two sounds, one after another, the first one is read.
    longer = file;
    longer.insert(longer.end(), file.begin(), file.end());
    const auto first = read_ogg(longer);
    REQUIRE(first.value);
    CHECK((first.value->values == whole.value->values));

    for (std::size_t size = 0; size < file.size(); size += 13) {
        const auto result = read_ogg(std::span(file).first(size));
        CHECK(result.value.has_value() == result.error.empty());
        if (size < last) {
            CHECK((!result.value || result.value->frames() < whole.value->frames()));
        }
    }
}

TEST_CASE("a page says where the sound begins and ends") {
    auto file = load("tones.ogg");
    std::vector<std::size_t> pages;
    for (std::size_t i = 0; i < file.size(); i += page_size(std::span(file).subspan(i))) {
        pages.push_back(i);
    }
    const auto put_position = [&](std::size_t page, std::uint64_t position) {
        for (std::size_t i = 0; i < 8; ++i) {
            file[page + 6 + i] = static_cast<std::byte>(position >> (8 * i) & 0xFF);
        }
        sign(file);
    };
    put_position(pages.back(), 1000);
    const auto result = read_ogg(file);
    REQUIRE(result.value);
    CHECK(result.value->frames() == 1000);

    // Hostile positions.
    for (const auto position : {std::uint64_t{0}, ~std::uint64_t{0}, ~std::uint64_t{0} >> 1,
                                std::uint64_t{1} << 63, (std::uint64_t{1} << 60) - 1}) {
        for (const auto page : pages) {
            file = load("tones.ogg");
            put_position(page, position);
            const auto other = read_ogg(file);
            CHECK(other.value.has_value() == other.error.empty());
        }
    }
}

TEST_CASE("damaged OGG files are refused") {
    const auto file = load("tones.ogg");
    CHECK(read_ogg({}).error == "this isn't an OGG file");
    auto wrong = file;
    wrong[60] ^= std::byte{1};
    CHECK(read_ogg(wrong).error == "the OGG file is damaged"); // The checksum is wrong.
    wrong = file;
    wrong[29] = std::byte{'V'}; // Not "vorbis".
    sign(wrong);
    CHECK(read_ogg(wrong).error == "the OGG file has no Vorbis sound");
    wrong = file;
    wrong[28 + 11] = std::byte{0}; // Channels.
    sign(wrong);
    CHECK(read_ogg(wrong).error == "the OGG file has a format that isn't supported");
}

TEST_CASE("changed OGG files do no harm") {
    const auto file = load("tones.ogg");
    std::mt19937 random(5);
    int read = 0;
    for (int i = 0; i < 400; ++i) {
        auto changed = file;
        const auto changes = 1 + random() % 4;
        for (std::uint32_t j = 0; j < changes; ++j) {
            changed[random() % changed.size()] = static_cast<std::byte>(random() & 0xFF);
        }
        sign(changed);
        const auto result = read_ogg(changed);
        CHECK(result.value.has_value() == result.error.empty());
        if (result.value) {
            ++read;
            CHECK(std::ranges::all_of(result.value->values,
                                      [](float value) { return std::isfinite(value); }));
        }
    }
    CHECK(read > 0);
}
