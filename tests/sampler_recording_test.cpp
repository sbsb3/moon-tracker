// How a Sampler records. The figures in the first tests are those of SunVox 2.1.4d; docs/sampler.md
// says what it was given.

#include "editor/instrument.h"
#include "editor/module_types.h"
#include "engine/engine.h"
#include "engine/player.h"
#include "engine/sound_recorder.h"
#include "modules/sampler.h"
#include "tests/allocation_counter.h"
#include "tests/song_writer.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <thread>
#include <utility>
#include <vector>

using namespace tracker;
using namespace tracker::tests;
using engine::Engine;
using engine::Player;
using engine::SoundRecorder;
using modules::Sampler;
using modules::SoundFormat;

namespace {

constexpr std::uint8_t threshold_number = 6;
constexpr std::uint8_t record_number = 8;
constexpr std::uint8_t on_play_number = 0x7F;
constexpr std::uint8_t mono_number = 0x7E;
constexpr std::uint8_t reduced_number = 0x7D;
constexpr std::uint8_t sixteen_bits_number = 0x7C;
constexpr std::uint8_t until_stop_number = 0x7B;

struct Take {
    std::uint32_t module = 0;
    SoundFormat format;
    std::vector<float> values;
    bool ended = false;

    bool operator==(const Take&) const = default;
};

struct Stereo {
    std::vector<float> left;
    std::vector<float> right;
};

/// Rises by 1/32768 with each frame, and falls half as fast on the right.
Stereo rising(std::size_t frames, std::size_t first = 1) {
    Stereo sound;
    for (std::size_t i = 0; i < frames; ++i) {
        sound.left.push_back(static_cast<float>(first + i) / 32768.0F);
        sound.right.push_back(static_cast<float>(first + i) / -65536.0F);
    }
    return sound;
}

/// An Input that feeds a Sampler, which is in slot 2.
core::Project song() {
    auto result =
        make_song({make_output({2}), make_synth("Input", {256, 1}), make_synth("Sampler")});
    result.modules[2]->inputs = {1};
    return result;
}

std::shared_ptr<const core::Project> shared(core::Project project) {
    return std::make_shared<const core::Project>(std::move(project));
}

class Studio {
public:
    explicit Studio(core::Project project = song(), std::size_t block = 1000000)
        : engine(shared(std::move(project)), {.smoothing = false}), block_(block) {
        engine.set_sound_recorder(recorder_.get());
        play(rising(10)); // Before the song starts.
    }

    void set(std::uint8_t controller, std::uint16_t value) {
        engine.automate(2, controller, value);
    }
    void play(const Stereo& outside) {
        std::vector<float> left(outside.left.size());
        std::vector<float> right(outside.left.size());
        for (std::size_t done = 0; done < left.size();) {
            const auto frames = std::min(block_, left.size() - done);
            engine.surround({.outside = {outside.left.data() + done, outside.right.data() + done}},
                            0);
            engine.render(std::span(left).subspan(done, frames),
                          std::span(right).subspan(done, frames));
            done += frames;
            fetch();
        }
        engine.surround({}, 0);
    }
    void fetch() {
        SoundRecorder::Piece piece;
        std::vector<float> values;
        while (recorder_->pop(piece, values)) {
            if (piece.type == SoundRecorder::Piece::Type::begin) {
                CHECK(piece.take == takes.size() + 1);
                takes.push_back({piece.module, piece.format, {}, false});
                continue;
            }
            auto& take = takes.at(piece.take - 1);
            CHECK_FALSE(take.ended);
            take.values.insert(take.values.end(), values.begin(), values.end());
            take.ended = piece.type == SoundRecorder::Piece::Type::end;
        }
        CHECK(recorder_->take_lost() == 0);
    }

private:
    std::unique_ptr<SoundRecorder> recorder_ = std::make_unique<SoundRecorder>();

public:
    Engine engine;
    std::vector<Take> takes;

private:
    std::size_t block_;
};

} // namespace

TEST_CASE("a Sampler records from the first loud frame on, as SunVox does") {
    struct Case {
        std::uint16_t threshold; ///< In a pattern.
        std::size_t frames;
        float first;
    };
    // Silence for 500 frames, then the right side falls by 1/8000 with each.
    Stereo sound{std::vector<float>(9000), std::vector<float>(9000)};
    for (std::size_t i = 500; i < 9000; ++i) {
        sound.right[i] = static_cast<float>(i - 499) / -8000.0F;
    }
    for (const auto& [threshold, frames, first] :
         {Case{0, 9000, 0.0F}, Case{14, 8497, -0.0005F}, Case{328, 8421, -0.01F},
          Case{16384, 4501, -0.5F}, Case{32768, 501, -1.0F}}) {
        CAPTURE(threshold);
        Studio studio;
        studio.set(threshold_number, threshold);
        studio.set(record_number, 2);
        studio.play(sound);
        studio.set(record_number, 0);
        studio.play(rising(100));
        REQUIRE(studio.takes.size() == 1);
        const auto& take = studio.takes[0];
        CHECK(take.ended);
        CHECK(take.module == 2);
        CHECK((take.format == SoundFormat{44100, 2, false}));
        REQUIRE(take.values.size() == frames * 2);
        CHECK(take.values[0] == 0.0F);
        CHECK(take.values[1] == first);
    }
}

TEST_CASE("a Sampler records in mono, with half the rate and for 16 bits") {
    // With half the rate, the last values differ from SunVox's, which counts anew in every block.
    struct Case {
        std::vector<std::uint8_t> options;
        SoundFormat format;
        std::size_t values;
        std::vector<int> first; ///< In 1/65536.
        int last;
    };
    for (const auto& [options, format, values, first, last] :
         {Case{{mono_number}, {44100, 1, false}, 5987, {28, 30, 32}, 12000},
          Case{{reduced_number}, {22050, 2, false}, 5988, {28, -14, 32, -16}, -6000},
          Case{{sixteen_bits_number}, {44100, 2, true}, 11974, {28, -14, 30, -15}, -6000},
          Case{{mono_number, reduced_number, sixteen_bits_number},
               {22050, 1, true},
               2994,
               {28, 32, 36},
               12000}}) {
        for (const std::size_t block : {1U, 77U, 100000U}) {
            CAPTURE(block);
            Studio studio(song(), block);
            for (const auto option : options) {
                studio.set(option, 1);
            }
            studio.set(record_number, 2);
            studio.play(rising(6000));
            studio.set(record_number, 0);
            studio.play(rising(1));
            REQUIRE(studio.takes.size() == 1);
            const auto& take = studio.takes[0];
            CHECK((take.format == format));
            REQUIRE(take.values.size() == values);
            for (std::size_t i = 0; i < first.size(); ++i) {
                CHECK(take.values[i] * 65536.0F == static_cast<float>(first[i]));
            }
            CHECK(take.values.back() * 65536.0F == static_cast<float>(last));
        }
    }
}

TEST_CASE("the threshold of a recording in mono is for the left side") {
    Studio studio;
    studio.set(mono_number, 1);
    studio.set(record_number, 2);
    Stereo sound{std::vector<float>(3000), std::vector<float>(3000, 0.5F)};
    std::fill(sound.left.begin() + 2000, sound.left.end(), 0.25F);
    studio.play(sound);
    REQUIRE(studio.takes.size() == 1);
    CHECK((studio.takes[0].values == std::vector<float>(1000, 0.25F)));
}

TEST_CASE("a pause leaves the sound out, and the threshold counts only once") {
    Studio studio;
    studio.set(record_number, 1); // Nothing to pause yet.
    studio.play(rising(3000));
    CHECK(studio.takes.empty());
    studio.set(record_number, 2);
    studio.play(rising(3000));
    studio.set(record_number, 1);
    studio.play(rising(500));
    studio.set(record_number, 2);
    studio.set(record_number, 2); // Goes on.
    studio.play({std::vector<float>(1000), std::vector<float>(1000)});
    studio.play(rising(500));
    studio.set(record_number, 0);
    studio.play(rising(10));
    REQUIRE(studio.takes.size() == 1);
    REQUIRE(studio.takes[0].values.size() == 4487 * 2);
    CHECK(studio.takes[0].values[2986 * 2] == 3000 / 32768.0F);
    CHECK(studio.takes[0].values[2987 * 2] == 0.0F);
}

TEST_CASE("patterns start and end a recording on the frame, whatever the size of the blocks") {
    // A line lasts 5292 frames.
    auto project = song();
    auto pattern = make_pattern(1, 16);
    cell(pattern, 0, 2) = {.module = 3, .controller = record_number, .value = 2};
    cell(pattern, 0, 6) = {.module = 3, .controller = record_number, .value = 0};
    place(project, std::move(pattern), 0);
    for (const std::size_t block : {64U, 1001U, 1000000U}) {
        CAPTURE(block);
        Studio studio(project, block);
        studio.engine.start();
        studio.play(rising(60000, 1000));
        REQUIRE(studio.takes.size() == 1);
        CHECK(studio.takes[0].ended);
        REQUIRE(studio.takes[0].values.size() == 21168 * 2); // As in SunVox.
        CHECK(studio.takes[0].values[0] == static_cast<float>(1000 + 2 * 5292) / 32768.0F);
    }
}

TEST_CASE("a Sampler can start and end a recording with the song") {
    auto project = song();
    place(project, make_pattern(1, 4), 0); // 21168 frames.
    for (const std::size_t block : {64U, 1000000U}) {
        CAPTURE(block);
        Studio studio(project, block);
        studio.engine.start();
        studio.play(rising(100, 1000));
        studio.engine.stop();
        CHECK(studio.takes.empty());
        studio.set(on_play_number, 1);
        studio.set(until_stop_number, 1);
        studio.play(rising(100, 1000));
        studio.engine.start();
        studio.play(rising(500, 1000));
        studio.engine.stop();
        studio.play(rising(500, 1000));
        REQUIRE(studio.takes.size() == 1);
        CHECK(studio.takes[0].ended);
        CHECK(studio.takes[0].values.size() == 500 * 2);
        studio.engine.start();
        studio.play(rising(30000, 1000)); // Until the last line is over.
        REQUIRE(studio.takes.size() == 2);
        CHECK(studio.takes[1].ended);
        CHECK(studio.takes[1].values.size() == 21168 * 2);
        studio.set(until_stop_number, 0);
        studio.engine.start();
        studio.play(rising(30000, 1000));
        REQUIRE(studio.takes.size() == 3);
        CHECK_FALSE(studio.takes[2].ended);
        CHECK(studio.takes[2].values.size() == 30000 * 2);
    }
}

TEST_CASE("a song that was saved while a Sampler recorded doesn't record by itself") {
    auto project = song();
    project.modules[2]->controllers = {256, 128, 1, 1, 8, 4, 128, 2};
    Studio studio(project);
    studio.engine.start();
    studio.play(rising(3000));
    CHECK(studio.takes.empty());
}

TEST_CASE("a recording goes on through edits, until its Sampler is replaced") {
    Studio studio;
    auto project = song();
    const auto edit = [&] {
        const auto update = studio.engine.prepare_update(shared(project));
        studio.engine.apply(*update);
    };
    studio.set(record_number, 2);
    studio.play(rising(1000, 1000));
    edit();
    studio.play(rising(1000, 2000));
    project.modules.emplace_back(make_generator({}));
    edit();
    studio.play(rising(1000, 3000));
    REQUIRE(studio.takes.size() == 1);
    CHECK_FALSE(studio.takes[0].ended);
    CHECK((studio.takes[0].values.size() == 6000));
    CHECK(studio.takes[0].values[5998] == 3999 / 32768.0F);
    editor::Sample sample;
    sample.values.assign(100, 0.5F);
    REQUIRE(editor::write_sample(*project.modules[2], 0, sample));
    edit();
    studio.play(rising(1000));
    REQUIRE(studio.takes.size() == 1);
    CHECK(studio.takes[0].ended);
    CHECK((studio.takes[0].values.size() == 6000));
    // The new one can record too, and ends when it is removed.
    studio.set(record_number, 2);
    studio.play(rising(1000, 1000));
    project.modules[2].reset();
    edit();
    studio.play(rising(10));
    REQUIRE(studio.takes.size() == 2);
    CHECK(studio.takes[1].ended);
}

TEST_CASE("a recording that nobody fetches loses sound, but not its end") {
    Player player(shared(song()), {.smoothing = false});
    const auto sound = rising(1000, 1000);
    std::vector<float> left(1000);
    std::vector<float> right(1000);
    const auto render = [&] {
        const auto before = thread_allocation_count();
        player.hear(sound.left, sound.right);
        player.render(left, right);
        CHECK(thread_allocation_count() == before);
    };
    REQUIRE(player.automate(2, record_number, 2));
    for (int i = 0; i < 300; ++i) {
        render();
    }
    REQUIRE(player.automate(2, record_number, 0));
    render();
    SoundRecorder::Piece piece;
    std::vector<float> values;
    REQUIRE(player.next_sound(piece, values));
    CHECK(piece.type == SoundRecorder::Piece::Type::begin);
    CHECK(piece.module == 2);
    const auto take = piece.take;
    std::size_t frames = 0;
    while (player.next_sound(piece, values) && piece.type == SoundRecorder::Piece::Type::sound) {
        CHECK(piece.take == take);
        frames += values.size() / 2;
    }
    CHECK(piece.type == SoundRecorder::Piece::Type::end);
    CHECK(frames > 200000);
    CHECK(frames + player.take_lost_sound() == 300000);
    CHECK(player.take_lost_sound() == 0);
    CHECK_FALSE(player.next_sound(piece, values));
}

TEST_CASE("recorded sound keeps its order between two threads") {
    SoundRecorder recorder;
    constexpr std::uint32_t pieces = 20000;
    std::thread audio([&] {
        std::vector<float> sound(100);
        const auto take = recorder.begin(1, {});
        for (std::uint32_t i = 0; i < pieces; ++i) {
            std::ranges::fill(sound, static_cast<float>(i));
            recorder.add(take, sound.data(), sound.data(), 100, 1);
        }
        recorder.end(take);
    });
    SoundRecorder::Piece piece;
    std::vector<float> values;
    bool same = true;
    float latest = -1.0F;
    std::uint64_t frames = 0;
    do {
        if (!recorder.pop(piece, values)) {
            piece.type = SoundRecorder::Piece::Type::begin;
            std::this_thread::yield();
        } else if (!values.empty()) {
            same = same && values.size() == 200 && values[0] > latest &&
                   std::ranges::count(values, values[0]) == 200;
            latest = values[0];
            frames += 100;
        }
    } while (piece.type != SoundRecorder::Piece::Type::end);
    audio.join();
    CHECK(same);
    CHECK(frames + recorder.take_lost() == std::uint64_t{pieces} * 100);
}

TEST_CASE("a recording becomes the first sample of a Sampler") {
    auto module = editor::make_module(*editor::find_module_type("Sampler"));
    CHECK_FALSE(editor::store_recording(module, {}, {}));
    const float bad = std::numeric_limits<float>::quiet_NaN();
    REQUIRE(editor::store_recording(module, {44100, 2, false}, {0.25F, bad, 3.0F, -0.5F}));
    auto sample = editor::read_sample(module, 0);
    REQUIRE(sample);
    CHECK((sample->values == std::vector<float>{0.25F, 0.0F, 3.0F, -0.5F}));
    CHECK(sample->channels == 2);
    CHECK((sample->format == editor::SampleFormat::float32));
    CHECK(sample->info.relative_note == 16); // As in SunVox.

    editor::Sample other;
    other.values = {0.5F};
    REQUIRE(editor::write_sample(module, 1, other));
    const auto& type = *editor::find_module_type("Sampler");
    const auto record =
        std::ranges::find(type.controllers, record_number, &modules::ControllerInfo::sunvox_number);
    REQUIRE(record != type.controllers.end());
    editor::set_controller(module, type, *record, Sampler::running);
    REQUIRE(editor::store_recording(module, {22050, 1, true}, {0.5F, -2.0F, 0.0F}));
    CHECK(editor::controller_value(module, *record) == Sampler::stopped);
    CHECK(editor::sample_count(module) == 2);
    CHECK(editor::read_sample(module, 1)->values.size() == 1);
    sample = editor::read_sample(module, 0);
    REQUIRE(sample);
    CHECK((sample->values == std::vector<float>{0.5F, -1.0F, 0.0F}));
    CHECK((sample->format == editor::SampleFormat::int16));
    CHECK(sample->info.relative_note == 4);
}
