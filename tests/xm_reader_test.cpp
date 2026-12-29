#include "formats/mod_reader.h"
#include "formats/xm_reader.h"
#include "tests/xm_data.h"

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <ostream> // doctest prints strings with it.
#include <span>
#include <vector>

using namespace tracker;
using namespace tracker::tests;
using formats::XmCell;

TEST_CASE("an XM song is read") {
    auto song =
        small_xm(2, 3, {{49, 1, 0x30, 4, 0x82}, {}, {}, {0, 0, 0, 0xF, 3}, {97, 0, 0, 0, 0}});
    song.orders = {0, 1, 0};
    song.restart = 1;
    song.speed = 5;
    song.bpm = 140;
    song.patterns.push_back({64, {}});
    const auto result = formats::read_xm(write_xm(song));
    REQUIRE(result.value.has_value());
    CHECK(result.issues.empty());
    const auto& read = *result.value;
    CHECK(read.name == "Test");
    CHECK_FALSE(read.from_mod);
    CHECK(read.linear_slides);
    CHECK(read.channels == 2);
    CHECK(read.speed == 5);
    CHECK(read.bpm == 140);
    CHECK(read.restart == 1);
    CHECK(read.orders == song.orders);
    REQUIRE(read.patterns.size() == 2);
    CHECK(read.patterns[0].rows == 3);
    CHECK(read.patterns[1].rows == 64);
    for (std::uint32_t row = 0; row < 3; ++row) {
        for (std::uint32_t c = 0; c < 2; ++c) {
            CHECK(read.cell(0, row, c) == song.cell(0, row, c));
        }
    }
    CHECK(read.cell(5, 0, 0) == XmCell{});

    REQUIRE(read.instruments.size() == 2);
    const auto& pad = read.instruments[1];
    CHECK(pad.name == "Pad");
    CHECK(pad.volume_envelope.on);
    CHECK(pad.volume_envelope.sustained);
    REQUIRE(pad.volume_envelope.points.size() == 3);
    CHECK(pad.volume_envelope.points[2].tick == 20);
    CHECK(pad.volume_envelope.sustain == 1);
    CHECK(pad.fadeout == 256);
    REQUIRE(pad.samples.size() == 1);
    CHECK(pad.samples[0].name == "Wave");
    CHECK(pad.samples[0].volume == 32);
    CHECK(pad.samples[0].panning == 64);
    CHECK(pad.samples[0].relative_note == 12);
    CHECK(pad.samples[0].looped);
    CHECK(pad.samples[0].loop_length == 32);
    REQUIRE(pad.samples[0].values.size() == 32);
    CHECK(pad.samples[0].values[0] == 16000 / 32768.0F);
    CHECK(pad.samples[0].values[31] == -16000 / 32768.0F);
}

TEST_CASE("a MOD song is read") {
    auto song = small_xm(4, 64, {{49, 1, 0, 0xC, 0x20}, {37, 1, 0, 0, 0}, {72, 1, 0, 0, 0}});
    song.orders = {0, 0};
    song.restart = 127;
    const auto file = write_mod(song);
    CHECK(formats::is_mod(file));
    const auto result = formats::read_mod(file);
    REQUIRE(result.value.has_value());
    CHECK(result.issues.empty());
    const auto& read = *result.value;
    CHECK(read.from_mod);
    CHECK_FALSE(read.linear_slides);
    CHECK(read.channels == 4);
    CHECK(read.orders.size() == 2);
    CHECK(read.restart == 127);
    REQUIRE(read.patterns.size() == 1);
    for (std::uint32_t c = 0; c < 4; ++c) {
        CHECK(read.cell(0, 0, c) == song.cell(0, 0, c));
    }
    REQUIRE(read.instruments.size() == 31);
    const auto& sample = read.instruments[0].samples[0];
    CHECK(sample.volume == 48);
    CHECK(sample.finetune == -16);
    CHECK(sample.looped);
    CHECK(sample.loop_length == 32);
    REQUIRE(sample.values.size() == 32);
    CHECK(sample.values[0] == 100 / 128.0F);
    CHECK(sample.values[16] == -100 / 128.0F);
    CHECK(read.instruments[1].samples[0].values.empty());
    CHECK_FALSE(read.instruments[1].samples[0].looped);
}

TEST_CASE("the mark of a MOD song tells the number of channels") {
    const auto channels = [](std::string_view mark) {
        const auto result = formats::read_mod(write_mod(small_xm(4, 64, {}), mark));
        return result.value ? result.value->channels : 0U;
    };
    CHECK(channels("M!K!") == 4);
    CHECK(channels("FLT4") == 4);
    CHECK(channels("6CHN") == 6);
    CHECK(channels("CD81") == 8);
    CHECK(channels("12CH") == 12);
    CHECK(channels("TDZ3") == 3);
    CHECK(channels("0CHN") == 0);
    CHECK(channels("00CH") == 0);
    CHECK(channels("FLT8") == 0); // Its patterns are stored in another way.
    CHECK(channels("text") == 0);
}

TEST_CASE("damaged XM and MOD songs do no harm") {
    const auto song = small_xm(4, 64, {{49, 1, 0, 0, 0}, {50, 2, 0, 0, 0}});
    const auto xm = write_xm(song);
    for (std::size_t size = 0; size < xm.size(); ++size) {
        const auto result = formats::read_xm(std::span(xm).first(size));
        if (result.value) {
            CHECK(result.issues.size() == 1);
        } else {
            CHECK_FALSE(result.error.empty());
        }
    }
    const auto mod = write_mod(song);
    for (std::size_t size = 0; size < mod.size(); ++size) {
        const auto result = formats::read_mod(std::span(mod).first(size));
        CHECK(result.value.has_value() == (size >= 1084));
        CHECK(result.issues.size() == (result.value ? 1 : 0));
    }

    const auto with = [&](std::size_t place, std::uint8_t value) {
        auto file = xm;
        file[place] = static_cast<std::byte>(value);
        return formats::read_xm(file);
    };
    CHECK_FALSE(with(0, 'e').value);
    CHECK_FALSE(with(58, 3).value); // The version.
    CHECK_FALSE(with(68, 0).value); // No channels.
    CHECK_FALSE(with(68, 200).value);
    auto short_header = xm;
    short_header[60] = std::byte{19}; // Itself and the settings need 20 bytes.
    short_header[61] = std::byte{0};
    CHECK_FALSE(formats::read_xm(short_header).value);
    const auto long_pattern = with(336 + 6, 9); // More than 256 rows.
    REQUIRE(long_pattern.value);
    CHECK(long_pattern.value->patterns[0].rows == 256);
    CHECK(long_pattern.issues.size() >= 1);
}

TEST_CASE("packed samples of an XM song are left out") {
    auto file = write_xm(small_xm(2, 1, {}));
    // The headers of the first sample: behind the pattern, whose cells take a byte each, and the
    // settings of its instrument.
    const std::size_t header = 336 + 9 + 2 + 263;
    file[header + 14] = std::byte{0x01}; // 8 bits.
    file[header + 17] = std::byte{0xAD};
    // The sound takes 16 bytes for a table and half a byte for each value.
    file.erase(file.begin() + header + 40 + 48, file.begin() + header + 40 + 64);
    const auto result = formats::read_xm(file);
    REQUIRE(result.value);
    CHECK(result.issues.size() == 1);
    CHECK(result.value->instruments[0].samples[0].values.empty());
    CHECK(result.value->instruments[1].samples[0].values.size() == 32);
}
