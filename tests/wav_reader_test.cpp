#include "formats/wav_reader.h"
#include "formats/wav_writer.h"
#include "tests/instrument_data.h"

#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <limits>
#include <ostream> // doctest prints strings with it.
#include <span>
#include <sstream>
#include <string>
#include <vector>

using namespace tracker;
using formats::read_wav;

namespace {

using Bytes = std::vector<std::byte>;

void append(Bytes& bytes, const std::string& text) {
    for (const char c : text) {
        bytes.push_back(static_cast<std::byte>(c));
    }
}
void append(Bytes& bytes, std::uint32_t value, std::size_t size) {
    bytes.resize(bytes.size() + size);
    tests::put(bytes, bytes.size() - size, value, size);
}

Bytes wav(std::uint32_t format, std::uint32_t channels, std::uint32_t bits, const Bytes& sound,
          std::uint32_t rate = 22050) {
    Bytes bytes;
    append(bytes, "RIFF");
    append(bytes, 0, 4); // Wrong, as in many files.
    append(bytes, "WAVEjunk");
    append(bytes, 3, 4); // Odd, so a padding byte follows.
    append(bytes, "abc!");
    append(bytes, "fmt ");
    append(bytes, 16, 4);
    append(bytes, format, 2);
    append(bytes, channels, 2);
    append(bytes, rate, 4);
    append(bytes, 0, 4);
    append(bytes, 0, 2);
    append(bytes, bits, 2);
    append(bytes, "data");
    append(bytes, static_cast<std::uint32_t>(sound.size()), 4);
    bytes.insert(bytes.end(), sound.begin(), sound.end());
    return bytes;
}

Bytes values(std::initializer_list<std::uint32_t> list, std::size_t size) {
    Bytes bytes;
    for (const auto value : list) {
        append(bytes, value, size);
    }
    return bytes;
}

} // namespace

TEST_CASE("WAV integers of every size become floats") {
    using List = std::vector<float>;
    CHECK(read_wav(wav(1, 1, 8, values({0, 128, 192}, 1))).value->values == List{-1, 0, 0.5F});
    CHECK(read_wav(wav(1, 1, 16, values({0x8000, 0, 0x4000}, 2))).value->values ==
          List{-1, 0, 0.5F});
    CHECK(read_wav(wav(1, 1, 24, values({0x800000, 0, 0x400000}, 3))).value->values ==
          List{-1, 0, 0.5F});
    const auto result = read_wav(wav(1, 1, 32, values({0x80000000, 0, 0x40000000}, 4)));
    CHECK(result.value->values == List{-1, 0, 0.5F});
    CHECK(result.value->sample_rate == 22050);
    CHECK_FALSE(result.value->fits_16_bits);
}

TEST_CASE("WAV channels beyond the second are left out") {
    const auto result = read_wav(wav(1, 3, 16, values({0x4000, 0xC000, 1, 0, 0x4000, 1}, 2)));
    REQUIRE(result.value);
    CHECK(result.value->channels == 2);
    CHECK(result.value->frames() == 2);
    CHECK(result.value->values == std::vector{0.5F, -0.5F, 0.0F, 0.5F});
}

TEST_CASE("our own WAV files can be read") {
    std::ostringstream stream;
    const std::array left{0.25F, -1.5F};
    const std::array right{0.0F, 1.0F};
    formats::write_wav_header(stream, 48000, 2);
    formats::write_wav_samples(stream, left, right);
    const auto text = stream.str();
    const auto result = read_wav(std::as_bytes(std::span(text)));
    REQUIRE(result.value);
    CHECK(result.value->sample_rate == 48000);
    CHECK(result.value->values == std::vector{0.25F, 0.0F, -1.5F, 1.0F});
}

TEST_CASE("damaged WAV files are cut or rejected") {
    const auto good = wav(1, 2, 16, values({1, 2, 3, 4}, 2));
    // Cut anywhere, a file gives fewer frames or an error.
    for (std::size_t size = 0; size < good.size(); ++size) {
        const auto result = read_wav(std::span(good).first(size));
        CHECK(result.value.has_value() == result.error.empty());
        CHECK((!result.value || result.value->frames() == 1));
    }
    for (const auto& bad : {wav(1, 0, 16, values({1}, 2)), wav(1, 0xFFFF, 16, values({1}, 2)),
                            wav(1, 1, 0, values({1}, 2)), wav(1, 1, 12, values({1}, 2)),
                            wav(2, 1, 16, values({1}, 2)), wav(3, 1, 16, values({1}, 2)),
                            wav(1, 1, 16, values({1}, 2), 0),
                            wav(1, 1, 16, values({1}, 2), 0xFFFFFFFF), wav(1, 1, 16, {})}) {
        const auto result = read_wav(bad);
        CHECK_FALSE(result.value);
        CHECK_FALSE(result.error.empty());
    }
    const auto infinite = std::bit_cast<std::uint32_t>(std::numeric_limits<float>::infinity());
    CHECK(read_wav(wav(3, 1, 32, values({infinite}, 4))).value->values == std::vector{0.0F});
}
