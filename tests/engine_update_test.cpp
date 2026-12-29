#include "engine/engine.h"
#include "tests/allocation_counter.h"
#include "tests/playback_songs.h"
#include "tests/random_edits.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <ostream> // doctest prints strings with it.
#include <random>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace tracker;
using namespace tracker::tests;
using engine::Engine;

namespace {

using Updates = std::vector<std::unique_ptr<Engine::Update>>;

std::shared_ptr<const core::Project> shared(core::Project song) {
    return std::make_shared<const core::Project>(std::move(song));
}

/// Both channels, one after the other.
std::vector<float> render(Engine& engine, std::size_t frames, std::size_t block = 512) {
    std::vector<float> sound(frames * 2);
    for (std::size_t done = 0; done < frames;) {
        const auto count = std::min(block, frames - done);
        engine.render(std::span(sound).subspan(done, count),
                      std::span(sound).subspan(frames + done, count));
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

float largest_step(std::span<const float> samples) {
    float result = 0.0F;
    for (std::size_t i = 1; i < samples.size(); ++i) {
        result = std::max(result, std::fabs(samples[i] - samples[i - 1]));
    }
    return result;
}

void update(Engine& engine, core::Project song) {
    const auto prepared = engine.prepare_update(shared(std::move(song)));
    engine.apply(*prepared);
}

/// A held note on module 1, which has a triangle wave and stops at once.
core::Project held_note(std::uint32_t lines = 64) {
    auto song = make_song({make_output({1}), make_generator({128, 0, 128, 0, 0, 8, 0, 1})});
    auto pattern = make_pattern(2, lines);
    tests::cell(pattern, 0, 0) = note(60, 1);
    place(song, std::move(pattern), 0);
    return song;
}

core::Pattern& pattern_of(core::Project& song, std::size_t slot) {
    return std::get<core::Pattern>(song.patterns.at(slot).content);
}

} // namespace

TEST_CASE("an update without changes can't be heard") {
    for (const auto& song : all_songs()) {
        if (song.name.starts_with("random") && song.name.size() > 7) {
            continue;
        }
        CAPTURE(song.name);
        const auto project = shared(song.project);
        Engine plain(project, {});
        Engine updated(project, {});
        plain.start();
        updated.start();
        bool same = true;
        for (int i = 0; i < 40; ++i) {
            update(updated, song.project);
            same = same && render(plain, 1111) == render(updated, 1111);
        }
        CHECK(same);
        CHECK(updated.issues() == plain.issues());
    }
}

TEST_CASE("edits don't depend on the block size, and don't allocate on the audio thread") {
    int audible = 0;
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        CAPTURE(seed);
        std::vector<std::vector<float>> sounds;
        for (const std::size_t block : {2048U, 1U, 100U, 257U}) {
            auto song = random_song(seed);
            song.ticks_per_line = 1; // To get further into the song.
            std::mt19937 random(seed);
            Engine engine(shared(song), {.loop = true});
            engine.start();
            std::vector<float> sound;
            std::size_t allocations = 0;
            Updates used; // Freed later, or the count would be harder to read.
            for (int i = 0; i < 60; ++i) {
                edit_randomly(song, random);
                auto prepared = engine.prepare_update(shared(song));
                const auto before = allocation_count();
                engine.apply(*prepared);
                allocations += allocation_count() - before;
                used.push_back(std::move(prepared));
                const auto part = render(engine, 503 + static_cast<std::size_t>(i) * 7, block);
                sound.insert(sound.end(), part.begin(), part.end());
            }
            CHECK(allocations == 0);
            CHECK(
                std::all_of(sound.begin(), sound.end(), [](float s) { return std::isfinite(s); }));
            sounds.push_back(std::move(sound));
        }
        audible += largest(sounds[0]) > 0.0F ? 1 : 0;
        for (const auto& sound : sounds) {
            const bool same = sound == sounds[0];
            CHECK(same);
        }
    }
    CHECK(audible >= 9); // Some edits silence a song.
}

TEST_CASE("a note goes on while its song is edited") {
    auto song = held_note();
    Engine engine(shared(song), {});
    engine.start();
    static_cast<void>(render(engine, 10000));

    SUBCASE("a new note elsewhere") {
        tests::cell(pattern_of(song, 0), 1, 30) = note(40, 1);
        update(engine, song);
        CHECK(largest(render(engine, 2000)) > 0.1F);
    }
    SUBCASE("an effect module in between, then none") {
        song.modules.emplace_back(make_effect("Distortion", {}, {1}));
        song.modules[0]->inputs = {2};
        update(engine, song);
        CHECK(largest(render(engine, 2000)) > 0.1F);
        song.modules[0]->inputs = {1};
        song.modules[2].reset();
        update(engine, song);
        CHECK(largest(render(engine, 2000)) > 0.1F);
    }
    SUBCASE("disconnecting the module loses the note") {
        song.modules[0]->inputs.clear();
        update(engine, song);
        CHECK(largest(render(engine, 2000)) == 0.0F);
        song.modules[0]->inputs = {1};
        update(engine, song);
        CHECK(largest(render(engine, 2000)) == 0.0F);
    }
    SUBCASE("another type in the same slot is a new module") {
        song.modules[1] = make_synth("Kicker");
        update(engine, song);
        CHECK(largest(render(engine, 2000)) == 0.0F);
    }
    CHECK(engine.playing());
}

TEST_CASE("notes are released when an edit takes their track away") {
    auto song = held_note();
    auto other = make_pattern(1, 64);
    place(song, std::move(other), 0); // So that the song goes on.
    Engine engine(shared(song), {});
    engine.start();
    static_cast<void>(render(engine, 10000));

    SUBCASE("without the pattern") { song.patterns[0].content = std::monostate{}; }
    SUBCASE("with the pattern somewhere else") { song.patterns[0].x = 40; }
    SUBCASE("with fewer lines") { pattern_of(song, 0).lines = 1; }
    SUBCASE("with fewer slots") {
        song.patterns.erase(song.patterns.begin());
        pattern_of(song, 0).lines = 60;
    }
    SUBCASE("with fewer tracks") {
        pattern_of(song, 0) = make_pattern(1, 64);
        auto& pattern = pattern_of(song, 0);
        pattern.tracks = 0;
        pattern.events.clear();
    }
    update(engine, song);
    static_cast<void>(render(engine, 1000));
    if (song.patterns.size() > 1) {
        CHECK(largest(render(engine, 2000)) == 0.0F);
        CHECK(engine.playing());
    } else {
        // The slot has another pattern now, whose first track goes on with the note.
        CHECK(largest(render(engine, 2000)) > 0.0F);
    }
}

TEST_CASE("a pattern that is moved to the current line joins in") {
    auto song = make_song({make_output({1}), make_generator({128, 0, 128, 0, 0, 8, 0, 1})});
    auto pattern = make_pattern(1, 32);
    for (std::uint32_t line = 0; line < 32; ++line) {
        tests::cell(pattern, 0, line) = note(60, 1);
    }
    place(song, make_pattern(1, 64), 0);
    place(song, std::move(pattern), 200);
    Engine engine(shared(song), {});
    engine.start();
    CHECK(largest(render(engine, 20000)) == 0.0F);
    song.patterns[1].x = 0;
    update(engine, song);
    CHECK(largest(render(engine, 6000)) > 0.1F);
}

TEST_CASE("an edit changes only the controllers that differ") {
    auto song = held_note();
    // The pattern turns the volume down to a quarter.
    tests::cell(pattern_of(song, 0), 1, 1) = control(1, 0x8000 / 8, 1);
    Engine engine(shared(song), {});
    engine.start();
    static_cast<void>(render(engine, 10000));
    const float quiet = largest(render(engine, 4000));
    song.modules[1]->controllers[2] = 0; // Panning.
    update(engine, song);
    static_cast<void>(render(engine, 1000));
    CHECK(largest(render(engine, 4000)) == doctest::Approx(quiet));
    song.modules[1]->controllers[0] = 256;
    update(engine, song);
    static_cast<void>(render(engine, 1000));
    CHECK(largest(render(engine, 4000)) > quiet * 3.0F);
    song.modules[1]->controllers[0] = 9999; // Not valid, so the default of 128.
    update(engine, song);
    static_cast<void>(render(engine, 1000));
    CHECK(largest(render(engine, 4000)) == doctest::Approx(quiet * 4.0F).epsilon(0.05));
    CHECK(engine.issues() ==
          std::vector<std::string>{"Generator: Volume 9999 isn't supported; using 128"});
}

TEST_CASE("mute and the global volume don't click") {
    auto song = held_note();
    Engine engine(shared(song), {});
    engine.start();
    const auto steady = render(engine, 8000);
    const float step = largest_step(std::span(steady).first(8000)) * 1.1F;
    const float loud = largest(steady);

    song.modules[1]->flags |= core::Module::flag_mute;
    update(engine, song);
    auto sound = render(engine, 4000);
    CHECK(largest_step(std::span(sound).first(4000)) < step);
    CHECK(largest(std::span(sound).subspan(1000, 3000)) == 0.0F);

    song.modules[1]->flags &= ~core::Module::flag_mute;
    update(engine, song);
    sound = render(engine, 4000);
    CHECK(largest_step(std::span(sound).first(4000)) < step);
    CHECK(largest(sound) == doctest::Approx(loud).epsilon(0.01));

    song.global_volume = 40;
    update(engine, song);
    sound = render(engine, 4000);
    CHECK(largest_step(std::span(sound).first(4000)) < step);
    CHECK(largest(std::span(sound).subspan(1000, 3000)) ==
          doctest::Approx(loud / 2.0F).epsilon(0.01));
}

TEST_CASE("only an edit of the tempo changes the tempo") {
    auto song = held_note();
    tests::cell(pattern_of(song, 0), 1, 1) = effect(0x0F, 200);
    Engine engine(shared(song), {});
    engine.start();
    static_cast<void>(render(engine, 10000));
    CHECK(engine.sequencer().bpm() == 200);
    song.name = "Renamed";
    update(engine, song);
    CHECK(engine.sequencer().bpm() == 200);
    song.bpm = 60;
    update(engine, song);
    static_cast<void>(render(engine, 10000));
    CHECK(engine.sequencer().bpm() == 60);
    song.ticks_per_line = 1;
    update(engine, song);
    static_cast<void>(render(engine, 10000));
    CHECK(engine.sequencer().ticks_per_line() == 1);
}

TEST_CASE("a song can lose its patterns and modules while it plays") {
    for (const bool loop : {false, true}) {
        Engine engine(shared(held_note()), {.loop = loop});
        engine.start();
        static_cast<void>(render(engine, 10000));
        update(engine, {});
        CHECK(largest(render(engine, 20000)) == 0.0F);
        CHECK(engine.playing() == loop);
        update(engine, held_note());
        engine.start();
        CHECK(largest(render(engine, 2000)) > 0.1F);
    }
}

TEST_CASE("playback can start at a line and stop") {
    auto song = held_note();
    tests::cell(pattern_of(song, 0), 0, 10) = note(50, 1);
    Engine engine(shared(song), {});
    engine.start(9);
    CHECK(largest(render(engine, 5000)) == 0.0F);
    CHECK(engine.sequencer().line() == 9);
    CHECK(largest(render(engine, 2000)) > 0.1F);
    engine.stop();
    CHECK_FALSE(engine.playing());
    static_cast<void>(render(engine, 1000));
    CHECK(largest(render(engine, 2000)) == 0.0F);
    engine.start(100000); // The last line.
    static_cast<void>(render(engine, 100));
    CHECK(engine.sequencer().line() == 63);
}

TEST_CASE("a controller that needs prepare() is heard after an update") {
    const auto song_with = [](std::int32_t volume, std::int32_t resolution) {
        auto song =
            make_song({make_output({1}),
                       make_synth("SpectraVoice", {volume, 128, 0, 0, 8, 4, 1, resolution})});
        auto pattern = make_pattern(1, 64);
        tests::cell(pattern, 0, 0) = note(60, 1);
        tests::cell(pattern, 0, 4) = note(60, 1);
        place(song, std::move(pattern), 0);
        return song;
    };
    constexpr std::size_t frames = 10000; // Within the first note.
    Engine engine(shared(song_with(128, 1)), {});
    engine.start();
    CHECK(largest(render(engine, frames)) > 0.0F);
    // Another change lets the note go on, but this one has to replace the module.
    update(engine, song_with(100, 1));
    render(engine, 500); // Past the ramp.
    CHECK(largest(render(engine, 500)) > 0.0F);
    update(engine, song_with(100, 3));
    CHECK(largest(render(engine, 1000)) == 0.0F);
    const auto after = render(engine, 30000);

    // The new module knows nothing of the first note, which would change how the second begins.
    auto second_only = song_with(100, 3);
    tests::cell(pattern_of(second_only, 0), 0, 0) = {};
    Engine fresh(shared(second_only), {});
    fresh.start();
    render(fresh, frames + 2000);
    CHECK((render(fresh, 30000) == after)); // Without printing them all.
}

TEST_CASE("another polyphony replaces a Sampler only if it has an effect for each voice") {
    const auto song_with = [](bool effect, std::int32_t polyphony) {
        auto song =
            make_song({make_output({1}), make_synth("Sampler", {256, 128, 1, 1, polyphony})});
        tests::InstrumentData instrument;
        instrument.samples = {{.frames = 3000, .loop = 1, .loop_length = 3000}};
        instrument.fine = {{.flags = 1, .points = {{0, 32768}, {5000, 32768}}}};
        auto& data = song.modules[1]->data;
        data = tests::instrument_data(instrument);
        if (effect) {
            tests::add_effect(data, tests::effect_file("Amplifier", {}),
                              {{.flags = 1, .controller = 60, .points = {{0, 0}}}});
        }
        auto pattern = make_pattern(1, 64);
        tests::cell(pattern, 0, 0) = note(60, 1);
        place(song, std::move(pattern), 0);
        return song;
    };
    for (const bool effect : {false, true}) {
        CAPTURE(effect);
        Engine engine(shared(song_with(effect, 2)), {});
        engine.start();
        CHECK(largest(render(engine, 5000)) > 0.0F);
        update(engine, song_with(effect, 4));
        render(engine, 1000);
        CHECK((largest(render(engine, 5000)) > 0.0F) != effect);
        CHECK(engine.issues().empty());
    }
}

TEST_CASE("flags that an effect set stay until an edit changes them") {
    auto song = held_note();
    tests::cell(pattern_of(song, 0), 1, 1) = effect(0x13, 0x0001);
    tests::cell(pattern_of(song, 0), 1, 1).module = 2;
    Engine engine(shared(song), {});
    engine.start();
    CHECK(largest(render(engine, 5000)) > 0.1F);
    render(engine, 1000);
    CHECK(largest(render(engine, 1000)) == 0.0F);
    song.name = "Renamed";
    update(engine, song);
    CHECK(largest(render(engine, 1000)) == 0.0F);
    song.modules[1]->flags |= core::Module::flag_mute; // As it is already.
    update(engine, song);
    CHECK(largest(render(engine, 1000)) == 0.0F);
    song.modules[1]->flags &= ~core::Module::flag_mute;
    update(engine, song);
    CHECK(largest(render(engine, 1000)) > 0.1F);
}

TEST_CASE("a pattern repeats without a gap, also while it is edited") {
    for (const bool supertracks : {false, true}) {
        auto song = held_note(12);
        core::set_supertracks(song, supertracks);
        auto& pattern = pattern_of(song, 0);
        tests::cell(pattern, 1, 5) = note(67, 1);
        tests::cell(pattern, 0, 11) = note(52, 1);
        song.patterns[0].x = 7;
        auto alone = song;
        auto other = make_pattern(1, 64); // Not heard.
        tests::cell(other, 0, 0) = note(40, 1);
        tests::cell(other, 0, 8) = note(41, 1);
        place(alone, other, 0);
        song.patterns[0].x = 0;
        for (int i = 1; i < 4; ++i) {
            tests::place_clone(song, 0, i * 12);
        }
        Engine plain(shared(song), {});
        plain.start();
        const std::size_t frames = 44100 * 60 / 125 / 4 * 40;
        const auto expected = render(plain, frames);
        CHECK(largest(expected) > 0.1F);
        for (const std::size_t block : {std::size_t{64}, std::size_t{999}}) {
            Engine engine(shared(alone), {});
            engine.start_pattern(0);
            CHECK(render(engine, frames, block) == expected);
        }
        Engine updated(shared(alone), {});
        updated.start_pattern(0);
        std::vector<float> left;
        std::vector<float> right;
        for (std::size_t done = 0; done < frames; done += frames / 40) {
            update(updated, alone);
            const auto part = render(updated, frames / 40);
            const auto middle = part.begin() + static_cast<std::ptrdiff_t>(frames / 40);
            left.insert(left.end(), part.begin(), middle);
            right.insert(right.end(), middle, part.end());
        }
        left.insert(left.end(), right.begin(), right.end());
        CHECK(left == expected);
    }
}

TEST_CASE("slicing a pattern doesn't change how the song sounds") {
    // Notes that end before the cut, at it, or behind it. The last one needs supertracks.
    for (const auto& [supertracks, end, same] :
         {std::tuple{false, 7U, true}, std::tuple{false, 8U, true}, std::tuple{false, 10U, false},
          std::tuple{true, 8U, true}, std::tuple{true, 10U, true}, std::tuple{true, 99U, false}}) {
        CAPTURE(supertracks);
        CAPTURE(end);
        auto song = held_note(16);
        core::set_supertracks(song, supertracks);
        if (end < 16) {
            tests::cell(pattern_of(song, 0), 0, end) = note(core::NoteEvent::note_off, 0);
        }
        tests::cell(pattern_of(song, 0), 1, 8) = note(67, 1);
        tests::place_clone(song, 0, 16);
        auto sliced = song;
        CHECK(core::slice_is_heard(song, 1, 8) == !same);
        REQUIRE(core::slice_patterns(sliced, std::vector<std::size_t>{1}, 24).size() == 1);
        CHECK(sliced.patterns.size() == 4);
        Engine before(shared(song), {});
        Engine after(shared(sliced), {});
        before.start();
        after.start();
        CHECK((render(before, 200000) == render(after, 200000)) == same);
    }
}
