#include "formats/xi_reader.h"

#include "editor/instrument.h"
#include "editor/module_types.h"
#include "tests/instrument_data.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <ostream> // doctest prints strings with it.
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace tracker;
using formats::read_xi;

namespace {

using Bytes = std::vector<std::byte>;
using List = std::vector<float>;

struct StoredSample {
    std::uint32_t type = 0x10;
    Bytes sound;
    std::uint32_t loop_start = 0; ///< In bytes, like the next one.
    std::uint32_t loop_length = 0;
};

Bytes words(std::initializer_list<int> values) {
    Bytes bytes(values.size() * 2);
    std::size_t at = 0;
    for (const int value : values) {
        tests::put(bytes, at, static_cast<std::uint32_t>(value) & 0xFFFFU, 2);
        at += 2;
    }
    return bytes;
}

Bytes single_bytes(std::initializer_list<int> values) {
    Bytes bytes;
    for (const int value : values) {
        bytes.push_back(static_cast<std::byte>(value));
    }
    return bytes;
}

Bytes xi(const std::vector<StoredSample>& samples, bool from_sunvox = false) {
    Bytes bytes(298 + samples.size() * 40);
    const auto text = [&](std::size_t at, const std::string& value) {
        for (const char c : value) {
            bytes[at++] = static_cast<std::byte>(c);
        }
    };
    text(0, "Extended Instrument: ");
    text(21, "Bass\x80  ");
    text(43, "\x1A"
             "FastTracker v2.00   ");
    tests::put(bytes, 64, from_sunvox ? 0x5050U : 0x0102U, 2);
    for (std::size_t note = 48; note < 96; ++note) {
        bytes[66 + note] = std::byte{1};
    }
    // Volume: 0, 10 and 20 ticks. Panning: two points.
    for (const auto& [at, value] :
         std::initializer_list<std::pair<std::size_t, std::uint32_t>>{{162, 0},
                                                                      {164, 64},
                                                                      {166, 10},
                                                                      {168, 32},
                                                                      {170, 20},
                                                                      {172, 0},
                                                                      {210, 0},
                                                                      {212, 32},
                                                                      {214, 5},
                                                                      {216, 99},
                                                                      {272, 0x123},
                                                                      {296, 0}}) {
        tests::put(bytes, at, value, 2);
    }
    const auto numbers = single_bytes({3, 2, 1, 0, 2, 1, 0, 1, 7, 1, 2, 11, 12, 13});
    std::ranges::copy(numbers, bytes.begin() + 258);
    if (from_sunvox) {
        const auto more = single_bytes({32, 5, 128, -6});
        std::ranges::copy(more, bytes.begin() + 274);
    }
    tests::put(bytes, 296, static_cast<std::uint32_t>(samples.size()), 2);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto at = 298 + i * 40;
        tests::put(bytes, at, static_cast<std::uint32_t>(samples[i].sound.size()), 4);
        tests::put(bytes, at + 4, samples[i].loop_start, 4);
        tests::put(bytes, at + 8, samples[i].loop_length, 4);
        bytes[at + 12] = std::byte{48};
        bytes[at + 13] = std::byte{0xFB}; // -5
        bytes[at + 14] = static_cast<std::byte>(samples[i].type);
        bytes[at + 15] = std::byte{200};
        bytes[at + 16] = std::byte{7};
        text(at + 18, "low");
    }
    for (const auto& sample : samples) {
        bytes.insert(bytes.end(), sample.sound.begin(), sample.sound.end());
    }
    return bytes;
}

formats::XiSample first_sample(const Bytes& file) {
    const auto result = read_xi(file);
    REQUIRE(result.value);
    REQUIRE_FALSE(result.value->samples.empty());
    return result.value->samples[0];
}

List scaled(std::initializer_list<int> values, float scale) {
    List list;
    for (const int value : values) {
        list.push_back(static_cast<float>(value) / scale);
    }
    return list;
}

} // namespace

TEST_CASE("the settings of an XI instrument are read") {
    const auto result = read_xi(xi({{.sound = words({1})}, {.sound = words({2})}}));
    REQUIRE(result.value);
    const auto& instrument = *result.value;
    CHECK(instrument.name == "Bass?");
    CHECK(instrument.sample_of_note[47] == 0);
    CHECK(instrument.sample_of_note[48] == 1);
    REQUIRE(instrument.volume_envelope.points.size() == 3);
    CHECK(instrument.volume_envelope.points[1].tick == 10);
    CHECK(instrument.volume_envelope.points[1].level == 32);
    CHECK(instrument.volume_envelope.sustain == 1);
    CHECK(instrument.volume_envelope.loop_end == 2);
    CHECK(instrument.volume_envelope.looped);
    REQUIRE(instrument.panning_envelope.points.size() == 2);
    CHECK(instrument.panning_envelope.sustain == 1);
    CHECK(instrument.panning_envelope.on);
    CHECK_FALSE(instrument.panning_envelope.sustained);
    CHECK(instrument.vibrato_type == 2);
    CHECK(instrument.vibrato_rate == 13);
    CHECK(instrument.fadeout == 0x123);
    CHECK(instrument.volume == 64);
    CHECK(instrument.relative_note == 0);
    REQUIRE(instrument.samples.size() == 2);
    CHECK(instrument.samples[1].name == "low");
    CHECK(instrument.samples[1].volume == 48);
    CHECK(instrument.samples[1].finetune == -5);
    CHECK(instrument.samples[1].panning == 200);
    CHECK(instrument.samples[1].relative_note == 7);
    CHECK(instrument.samples[1].values == scaled({2}, 32768));

    const auto sunvox = read_xi(xi({{.sound = words({1})}}, true));
    REQUIRE(sunvox.value);
    CHECK(sunvox.value->volume == 32);
    CHECK(sunvox.value->finetune == 5);
    CHECK(sunvox.value->relative_note == -6);
}

// The expected values are those that SunVox 2.1.4d has after it has loaded such files.
TEST_CASE("the samples of an XI instrument are read") {
    const auto sound = words({100, 1, 1, 1, 1000, 1, 1, 1});
    const List mono = scaled({100, 101, 102, 103, 1103, 1104, 1105, 1106}, 32768);
    const List halves = scaled({100, 1000, 101, 1001, 102, 1002, 103, 1003}, 32768);
    const auto forward =
        first_sample(xi({{.type = 0x11, .sound = sound, .loop_start = 4, .loop_length = 8}}));
    CHECK(forward.values == mono);
    CHECK(forward.channels == 1);
    CHECK(forward.looped);
    CHECK_FALSE(forward.ping_pong);
    CHECK(forward.loop_start == 2);
    CHECK(forward.loop_length == 4);
    const auto stereo =
        first_sample(xi({{.type = 0x32, .sound = sound, .loop_start = 4, .loop_length = 8}}));
    CHECK(stereo.values == halves);
    CHECK(stereo.channels == 2);
    CHECK(stereo.ping_pong);
    CHECK(stereo.loop_start == 1);
    CHECK(stereo.loop_length == 2);
    const auto small = first_sample(xi({{.type = 0x20, .sound = sound}}));
    CHECK(small.bits == 8);
    CHECK(small.values ==
          scaled({100, -24, 100, -21, 101, -20, 101, -20, 102, -19, 102, -19, 103, -18, 103, -18},
                 128));
    // FastTracker doesn't know the sign for stereo that SunVox uses.
    CHECK(first_sample(xi({{.type = 0x50, .sound = sound}})).channels == 1);

    const auto joined = first_sample(xi({{.type = 0x50, .sound = sound}}, true));
    CHECK(joined.channels == 2);
    CHECK(joined.values == mono);
    Bytes floats(8);
    tests::put(floats, 0, std::bit_cast<std::uint32_t>(0.5F), 4);
    tests::put(floats, 4, std::bit_cast<std::uint32_t>(-0.25F), 4);
    CHECK(first_sample(xi({{.type = 0x20, .sound = floats}}, true)).values == List{0.5F, -0.25F});
    CHECK_FALSE(read_xi(xi({{.type = 0x30, .sound = floats}}, true)).value); // Unknown.
}

TEST_CASE("damaged XI instruments are cut or rejected") {
    const auto good = xi({{.type = 0x32, .sound = words({1, 2, 3, 4})}, {.sound = words({5, 6})}});
    for (std::size_t size = 0; size <= good.size(); ++size) {
        const auto result = read_xi(std::span(good).first(size));
        CHECK(result.value.has_value() == result.error.empty());
        CHECK(result.value.has_value() == (size >= 298 + 80 + 2));
    }
    auto many = good;
    tests::put(many, 296, 129U, 2);
    CHECK(read_xi(many).error == "the XI instrument has too many samples");
    tests::put(many, 296, 3U, 2); // The third header is made of sound, but there are too few bytes.
    CHECK_FALSE(read_xi(many).value);
    auto points = good;
    points[258] = std::byte{255};
    tests::put(points, 298, 0xFFFFFFFFU, 4);
    const auto result = read_xi(points);
    REQUIRE(result.value);
    CHECK(result.value->volume_envelope.points.size() == 12);
}

TEST_CASE("an XI instrument takes the place of what a Sampler had") {
    auto module = editor::make_module(*editor::find_module_type("Sampler"));
    for (std::size_t i = 0; i < 4; ++i) {
        editor::Sample old;
        old.values = {0.5F};
        REQUIRE(editor::write_sample(module, i, old));
    }
    module.data.push_back({0x101, {std::byte{1}}, {}, {}}); // Options from later versions.
    const auto file = read_xi(
        xi({{}, {.type = 0x11, .sound = words({1, 2, 3, 4}), .loop_start = 2, .loop_length = 400}},
           true));
    REQUIRE(file.value);
    editor::write_instrument(module, *file.value);
    CHECK(editor::sample_count(module) == 2);
    CHECK_FALSE(editor::read_sample(module, 0)); // It was empty in the file.
    const auto sample = editor::read_sample(module, 1);
    REQUIRE(sample);
    CHECK(sample->format == editor::SampleFormat::int16);
    CHECK(sample->values == scaled({1, 3, 6, 10}, 32768));
    CHECK((sample->info == editor::SampleInfo{.frames = 4,
                                              .loop = editor::LoopMode::forward,
                                              .loop_start = 1,
                                              .loop_length = 3,
                                              .volume = 64,
                                              .finetune = -5,
                                              .panning = 200,
                                              .relative_note = 7}));
    CHECK(editor::samples_of_notes(module)[48] == 1);
    const auto volume = editor::read_envelope(module, editor::EnvelopeKind::volume);
    CHECK((volume == editor::Envelope{.on = true,
                                      .sustained = true,
                                      .looped = true,
                                      .points = {{0, 64}, {10, 32}, {20, 0}},
                                      .sustain = 1,
                                      .loop_start = 0,
                                      .loop_end = 2}));
    const auto panning = editor::read_envelope(module, editor::EnvelopeKind::panning);
    CHECK(panning.points == std::vector<editor::EnvelopePoint>{{0, 32}, {5, 64}});
    const auto settings = editor::read_instrument_settings(module);
    CHECK((settings == editor::InstrumentSettings{.volume = 64,
                                                  .finetune = 5,
                                                  .relative_note = -6,
                                                  .fadeout = 0x123,
                                                  .vibrato_type = 2,
                                                  .vibrato_sweep = 11,
                                                  .vibrato_depth = 12,
                                                  .vibrato_rate = 13}));
    // The instrument, one sample with its sound, and the options.
    REQUIRE(module.data.size() == 4);
    CHECK(module.data.back().index == 0x101);
}
