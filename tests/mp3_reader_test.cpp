#include "formats/mp3_reader.h"

#include "formats/file_io.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <numbers>
#include <ostream> // doctest prints strings with it.
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace tracker;
using formats::is_mp3;
using formats::read_mp3;

namespace {

using Bytes = std::vector<std::byte>;

/// Made with FFmpeg and LAME from sine waves: 13230 frames.
Bytes tones() {
    auto file = formats::read_file(std::filesystem::path(TRACKER_TEST_DATA) / "tones.mp3");
    REQUIRE(file.error.empty());
    return file.bytes;
}

/// Where the first frame begins, after the tag.
std::size_t tag_size(const Bytes& file) {
    std::size_t size = 0;
    for (std::size_t i = 6; i < 10; ++i) {
        size = size << 7 | std::to_integer<std::size_t>(file[i]);
    }
    return size + 10;
}

} // namespace

TEST_CASE("an MP3 file sounds like what it was made from") {
    const auto file = tones();
    CHECK(is_mp3(file));
    const auto result = read_mp3(file);
    REQUIRE(result.value);
    CHECK(result.value->sample_rate == 44100);
    CHECK(result.value->channels == 2);
    // The silence that the encoder adds at both ends is gone.
    REQUIRE(result.value->frames() == 13230);
    double error = 0;
    double energy = 0;
    for (std::size_t i = 0; i < result.value->frames(); ++i) {
        const double turns = 2.0 * std::numbers::pi * static_cast<double>(i) / 44100;
        const double left = 0.5 * std::sin(turns * 441);
        const double right = i % 4410 < 882 ? 0.5 * std::sin(turns * 1470) : 0.0;
        error += std::pow(result.value->values[2 * i] - left, 2) +
                 std::pow(result.value->values[2 * i + 1] - right, 2);
        energy += left * left + right * right;
    }
    // FFmpeg's decoder gives 25.1 dB for this file.
    CHECK(10 * std::log10(energy / error) > 25.0);
}

TEST_CASE("MP3 files are recognized without a tag, but other data isn't one") {
    const auto file = tones();
    Bytes bare(file.begin() + static_cast<std::ptrdiff_t>(tag_size(file)), file.end());
    CHECK(is_mp3(bare));
    CHECK(read_mp3(bare).value);
    bare.insert(bare.begin(), 500, std::byte{0});
    CHECK(is_mp3(bare));
    CHECK(read_mp3(bare).value);

    CHECK_FALSE(is_mp3({}));
    CHECK_FALSE(is_mp3(Bytes(1000, std::byte{0})));
    CHECK_FALSE(is_mp3(Bytes(1000, std::byte{0xFF}))); // Quiet raw data.
    std::mt19937 random(3);
    for (int i = 0; i < 1000; ++i) {
        Bytes noise(2000);
        for (auto& byte : noise) {
            byte = static_cast<std::byte>(random() & 0xFF);
        }
        noise[0] = std::byte{0xFF};
        noise[1] = std::byte{0xFB};
        CHECK_FALSE(is_mp3(noise));
    }
}

TEST_CASE("damaged MP3 files do no harm") {
    const auto file = tones();
    CHECK(read_mp3({}).error == "the MP3 file has no sound");
    const std::string_view tag = "ID3 and nothing else";
    CHECK(read_mp3(std::as_bytes(std::span(tag))).error == "the MP3 file has no sound");
    const auto check = [](const formats::SoundResult& result) {
        CHECK(result.value.has_value() == result.error.empty());
        CHECK((!result.value || std::ranges::all_of(result.value->values, [](float value) {
            return std::isfinite(value);
        })));
    };
    for (std::size_t size = 0; size < file.size(); size += 29) {
        check(read_mp3(std::span(file).first(size)));
    }
    std::mt19937 random(5);
    for (int i = 0; i < 300; ++i) {
        auto changed = file;
        for (int j = 0; j < 4; ++j) {
            changed[random() % changed.size()] = static_cast<std::byte>(random() & 0xFF);
        }
        check(read_mp3(changed));
    }
}
