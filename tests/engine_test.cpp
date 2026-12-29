#include "engine/engine.h"
#include "tests/allocation_counter.h"
#include "tests/playback_songs.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <ostream> // doctest prints strings with it.
#include <span>
#include <utility>
#include <vector>

using namespace tracker;
using namespace tracker::tests;
using engine::Engine;

namespace {

struct Sound {
    std::vector<float> left;
    std::vector<float> right;

    bool operator==(const Sound&) const = default;
};

std::shared_ptr<const core::Project> shared(core::Project song) {
    return std::make_shared<const core::Project>(std::move(song));
}

/// Renders in blocks whose sizes repeat.
Sound render(Engine& engine, std::size_t frames, const std::vector<std::size_t>& blocks) {
    Sound sound{std::vector<float>(frames), std::vector<float>(frames)};
    std::size_t done = 0;
    for (std::size_t i = 0; done < frames; ++i) {
        const auto count = std::min(blocks[i % blocks.size()], frames - done);
        engine.render(std::span(sound.left).subspan(done, count),
                      std::span(sound.right).subspan(done, count));
        done += count;
    }
    return sound;
}

float largest(std::span<const float> samples) {
    float result = 0.0F;
    for (const float sample : samples) {
        result = std::max(result, std::fabs(sample));
    }
    return result;
}

/// A held note on module 1.
core::Project held_note(core::Module output, core::Module generator) {
    auto song = make_song({std::move(output), std::move(generator)});
    auto pattern = make_pattern(1, 4);
    cell(pattern, 0, 0) = note(60, 1);
    place(song, std::move(pattern), 0);
    return song;
}

/// Every fourth song, so that the parts can run at the same time.
void check_block_sizes(std::size_t part) {
    std::size_t number = 0;
    // The longer random songs add little here.
    for (const auto& song : all_songs()) {
        if (number++ % 4 != part || (song.name.starts_with("random") && song.name.size() > 7) ||
            (song.name.starts_with("chain") && song.name.size() > 6) ||
            (song.name.starts_with("instrument") && song.name.size() > 11)) {
            continue;
        }
        CAPTURE(song.name);
        const auto project = shared(song.project);
        std::vector<Sound> sounds;
        for (const auto& blocks : std::vector<std::vector<std::size_t>>{
                 {4096}, {1}, {64}, {1, 0, 255, 256, 257, 881, 3000}}) {
            Engine engine(project, {});
            engine.start();
            sounds.push_back(render(engine, 60000, blocks));
        }
        CHECK(largest(sounds[0].left) > 0.0F);
        for (const auto& sound : sounds) {
            const bool same = sound == sounds[0]; // Kept apart, or a failure prints every sample.
            CHECK(same);
        }
    }
}

/// Every fourth song, as above.
void check_allocations(std::size_t part) {
    std::vector<float> left(4096);
    std::vector<float> right(4096);
    std::size_t number = 0;
    for (const auto& song : all_songs()) {
        if (number++ % 4 != part) {
            continue;
        }
        CAPTURE(song.name);
        Engine engine(shared(song.project), {.loop = true});
        const auto before = allocation_count();
        engine.start();
        for (int i = 0; i < 40; ++i) {
            engine.render(left, right);
        }
        const auto after = allocation_count();
        CHECK(after == before);
    }
}

} // namespace

TEST_CASE("output doesn't depend on the block size: part 1") { check_block_sizes(0); }
TEST_CASE("output doesn't depend on the block size: part 2") { check_block_sizes(1); }
TEST_CASE("output doesn't depend on the block size: part 3") { check_block_sizes(2); }
TEST_CASE("output doesn't depend on the block size: part 4") { check_block_sizes(3); }

TEST_CASE("the sound of single modules adds up to the song at any block size") {
    auto song = random_song(3);
    const auto extra = song.modules.size();
    song.modules.emplace_back(make_generator({128, 0, 128, 0, 0})); // Linked to nothing.
    const auto project = shared(std::move(song));
    std::vector<std::size_t> modules{extra, 9999};
    for (const auto input : project->modules[0]->inputs) {
        if (project->has_module(input)) {
            modules.push_back(static_cast<std::size_t>(input));
        }
    }
    REQUIRE(modules.size() > 2);
    constexpr std::size_t frames = 20000;
    const auto run = [&](std::size_t block, Sound& whole) {
        // Not silent, to see that everything is written.
        std::vector<Sound> parts(modules.size(), Sound{std::vector<float>(frames, 9.0F),
                                                       std::vector<float>(frames, 9.0F)});
        std::vector<Engine::Stem> stems(modules.size());
        whole = {std::vector<float>(frames), std::vector<float>(frames)};
        Engine engine(project, {});
        engine.start();
        for (std::size_t done = 0; done < frames;) {
            const auto count = std::min(block, frames - done);
            for (std::size_t i = 0; i < stems.size(); ++i) {
                stems[i] = {modules[i], std::span(parts[i].left).subspan(done, count),
                            std::span(parts[i].right).subspan(done, count)};
            }
            const auto before = allocation_count();
            engine.render(std::span(whole.left).subspan(done, count),
                          std::span(whole.right).subspan(done, count), stems);
            CHECK(allocation_count() == before);
            done += count;
        }
        return parts;
    };
    Sound whole;
    const auto parts = run(4096, whole);
    CHECK(largest(whole.left) > 0.0F);
    CHECK(largest(parts[0].left) == 0.0F);
    CHECK(largest(parts[1].right) == 0.0F);
    float difference = 0.0F;
    for (std::size_t i = 0; i < frames; ++i) {
        float left = 0.0F;
        float right = 0.0F;
        for (const auto& part : parts) {
            left += part.left[i];
            right += part.right[i];
        }
        difference = std::max(
            {difference, std::fabs(left - whole.left[i]), std::fabs(right - whole.right[i])});
    }
    CHECK(difference < 1e-5F); // Only the rounding of the sums.
    for (const std::size_t block : {std::size_t{1}, std::size_t{257}}) {
        Sound other;
        const bool same = run(block, other) == parts && other == whole;
        CHECK(same);
    }
}

TEST_CASE("rendering doesn't allocate: part 1") { check_allocations(0); }
TEST_CASE("rendering doesn't allocate: part 2") { check_allocations(1); }
TEST_CASE("rendering doesn't allocate: part 3") { check_allocations(2); }
TEST_CASE("rendering doesn't allocate: part 4") { check_allocations(3); }

TEST_CASE("engines are independent and can start again") {
    const auto project = shared(random_song(3));
    Engine first(project, {});
    Engine second(project, {});
    first.start();
    const auto once = render(first, 30000, {500});
    second.start();
    static_cast<void>(render(first, 700, {500}));
    const bool same = render(second, 30000, {500}) == once;
    CHECK(same);

    // This song changes no controllers, so it can be repeated.
    Engine again(shared(timeline_song()), {});
    again.start();
    const auto before = render(again, 30000, {500});
    again.start();
    const bool repeated = render(again, 30000, {500}) == before;
    CHECK(repeated);
}

TEST_CASE("the engine is silent before the start and stops after the last line") {
    Engine engine(shared(held_note(make_output({1}), make_generator({128, 0, 128, 0, 50}))), {});
    CHECK_FALSE(engine.playing());
    CHECK(largest(render(engine, 1000, {1000}).left) == 0.0F);
    engine.start();
    CHECK(engine.playing());
    CHECK(engine.song_frames() == 4 * 5292);
    CHECK(largest(render(engine, engine.song_frames(), {512}).left) > 0.1F);
    CHECK(engine.playing());
    CHECK(largest(render(engine, 100, {100}).left) > 0.0F); // The release.
    CHECK_FALSE(engine.playing());
    static_cast<void>(render(engine, 20000, {512}));
    CHECK(largest(render(engine, 1000, {1000}).left) == 0.0F);
}

TEST_CASE("a looping song goes on") {
    Engine engine(shared(held_note(make_output({1}), make_generator())), {.loop = true});
    engine.start();
    const auto sound = render(engine, 8 * 5292, {512});
    CHECK(engine.playing());
    CHECK(std::equal(sound.left.begin(), sound.left.begin() + 4 * 5292,
                     sound.left.begin() + 4 * 5292));
}

TEST_CASE("mute and solo choose what is heard") {
    constexpr auto mute = core::Module::flag_mute;
    constexpr auto solo = core::Module::flag_solo;
    const auto heard = [](std::uint32_t first_flags, std::uint32_t second_flags) {
        // Panned to opposite sides.
        auto first = make_generator({128, 0, 0});
        auto second = make_generator({128, 0, 256});
        first.flags |= first_flags;
        second.flags |= second_flags;
        auto song = make_song({make_output({1, 2}), first, second});
        auto pattern = make_pattern(2, 4);
        cell(pattern, 0, 0) = note(60, 1);
        cell(pattern, 1, 0) = note(60, 2);
        place(song, std::move(pattern), 0);
        Engine engine(shared(std::move(song)), {});
        engine.start();
        const auto sound = render(engine, 2000, {512});
        return std::pair(largest(sound.left) > 0.0F, largest(sound.right) > 0.0F);
    };
    CHECK(heard(0, 0) == std::pair(true, true));
    CHECK(heard(mute, 0) == std::pair(false, true));
    CHECK(heard(solo, 0) == std::pair(true, false));
    CHECK(heard(solo | mute, solo) == std::pair(true, true));
    CHECK(heard(solo, mute) == std::pair(true, false));
}

TEST_CASE("a new noise seed gives other noise") {
    const auto project = shared(held_note(make_output({1}), make_generator({128, 3})));
    const auto play = [&](std::uint32_t seed) {
        Engine engine(project, {.seed = seed});
        engine.start();
        return render(engine, 1000, {1000});
    };
    const bool same = play(1) == play(1);
    const bool different = play(1) != play(2);
    CHECK(same);
    CHECK(different);
}

TEST_CASE("the engine reports what it can't play") {
    auto odd = make_generator({128, 9, 128, 0, 0, 8, 0, 1, 0, 500, 3});
    odd.inputs = {2};
    auto unknown = make_generator({}, {1});
    unknown.type = "Mystery";
    auto song = make_song({make_output({1, 2}), odd, unknown});
    auto pattern = make_pattern(2, 2);
    cell(pattern, 0, 0) = note(60, 1);
    cell(pattern, 1, 0) = note(60, 2);
    place(song, std::move(pattern), 0);
    Engine engine(shared(std::move(song)), {});
    CHECK(engine.issues() ==
          std::vector<std::string>{"module type \"Mystery\" isn't available and stays silent",
                                   "Generator: Waveform 9 isn't supported; using 0",
                                   "Generator: controller 11 isn't supported",
                                   "1 links ignored because they form a loop"});
    engine.start();
    CHECK(largest(render(engine, 1000, {1000}).left) > 0.0F);
}

TEST_CASE("the engine copes with songs that have nothing to play") {
    for (const auto& song : {core::Project{}, make_song({make_output({})}), [] {
                                 core::Project no_output;
                                 no_output.modules = {std::nullopt, make_generator()};
                                 auto pattern = make_pattern(1, 1);
                                 cell(pattern, 0, 0) = note(1, 1);
                                 place(no_output, std::move(pattern), 0);
                                 return no_output;
                             }()}) {
        Engine engine(shared(song), {.loop = true});
        engine.start();
        CHECK(largest(render(engine, 2000, {300}).left) == 0.0F);
    }
}

TEST_CASE("more events than the queue holds are all delivered") {
    // Every cell starts a note, and the last line stops them all but one.
    auto song = make_song({make_output({1}), make_generator({128, 0, 128, 0, 0, 16})});
    auto pattern = make_pattern(1024, 3);
    for (std::uint32_t line = 0; line < 2; ++line) {
        for (std::uint32_t track = 0; track < pattern.tracks; ++track) {
            cell(pattern, track, line) = note(60, 1);
            cell(pattern, track, line).effect = 0x08;
            cell(pattern, track, line).value = 0x0102;
        }
    }
    for (std::uint32_t track = 0; track < pattern.tracks; ++track) {
        cell(pattern, track, 2) = note(track == 1023 ? 60 : 128, track == 1023 ? 1 : -1);
    }
    song.bpm = 65535;
    place(song, std::move(pattern), 0);
    for (int i = 1; i < 6; ++i) {
        place_clone(song, 0, 0);
    }
    Engine engine(shared(std::move(song)), {.smoothing = false});
    engine.start();
    static_cast<void>(render(engine, 21, {21})); // 12 ticks of 1.68 frames.
    const auto sound = render(engine, 5, {5});
    // One note from each of the 6 patterns.
    CHECK(largest(sound.left) > 0.0F);
    CHECK(largest(sound.left) <= 6 * 0.5F);
}

TEST_CASE("a delayed note starts at its part of the line") {
    for (const int part : {1, 16, 31}) {
        auto song = held_note(make_output({1}), make_generator({128, 1, 128, 0, 50}));
        auto& event = cell(std::get<core::Pattern>(song.patterns[0].content), 0, 0);
        event.effect = static_cast<std::uint8_t>(0x40 + part);
        Engine engine(shared(std::move(song)), {});
        engine.start();
        const auto sound = render(engine, 5292, {100}); // One line of 6 ticks.
        const auto first = std::find_if(sound.left.begin(), sound.left.end(),
                                        [](float sample) { return sample != 0.0F; });
        // Rounded up to a frame.
        CHECK(first - sound.left.begin() == (5292 * part + 31) / 32);
    }
}

TEST_CASE("bypass passes an effect's input on") {
    const auto play = [](bool effect, std::uint32_t flags, int command) {
        auto distortion = make_effect("Distortion", {64, 128, 100}, {1});
        distortion.flags |= flags;
        auto song = effect ? make_song({make_output({2}), make_generator(), distortion})
                           : make_song({make_output({1}), make_generator()});
        auto pattern = make_pattern(2, 4);
        cell(pattern, 0, 0) = note(60, 1);
        cell(pattern, 1, 1).module = 3;
        cell(pattern, 1, 1).effect = static_cast<std::uint8_t>(command);
        cell(pattern, 1, 1).value = 0x0100;
        place(song, std::move(pattern), 0);
        Engine engine(shared(std::move(song)), {});
        engine.start();
        static_cast<void>(render(engine, 7000, {300})); // Into the second line, past the ramp.
        return render(engine, 1000, {300});
    };
    const auto plain = play(false, 0, 0);
    CHECK(largest(plain.left) > 0.0F);
    const bool differs = play(true, 0, 0) != plain;
    const bool by_flag = play(true, core::Module::flag_bypass, 0) == plain;
    const bool by_effect = play(true, 0, 0x13) == plain;
    const bool reset = play(true, core::Module::flag_bypass, 0x14) == play(true, 0, 0);
    CHECK(differs);
    CHECK(by_flag);
    CHECK(by_effect);
    CHECK(reset);
}
