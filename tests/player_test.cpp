#include "engine/midi_sync.h"
#include "engine/player.h"
#include "tests/allocation_counter.h"
#include "tests/playback_songs.h"
#include "tests/random_edits.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <memory>
#include <ostream> // doctest prints strings with it.
#include <random>
#include <span>
#include <thread>
#include <utility>
#include <vector>

using namespace tracker;
using namespace tracker::tests;
using engine::MidiMap;
using engine::MidiMessage;
using engine::Player;

namespace {

std::shared_ptr<const core::Project> shared(core::Project song) {
    return std::make_shared<const core::Project>(std::move(song));
}

/// Two instruments without patterns, with square waves that stop at once.
core::Project instruments() {
    return make_song({make_output({1, 2}), make_generator({128, 2, 0, 0, 0, 8, 0, 1}),
                      make_generator({128, 2, 256, 0, 0, 8, 0, 1})});
}

struct Sound {
    std::vector<float> left;
    std::vector<float> right;

    /// Whether each side can be heard. The instruments above are panned to one side each.
    [[nodiscard]] std::pair<bool, bool> heard() const {
        const auto loud = [](float sample) { return std::fabs(sample) > 0.01F; };
        return {std::any_of(left.begin(), left.end(), loud),
                std::any_of(right.begin(), right.end(), loud)};
    }
};

Sound render(Player& player, std::size_t frames = 2000) {
    Sound sound{std::vector<float>(frames), std::vector<float>(frames)};
    player.render(sound.left, sound.right);
    return sound;
}

/// Renders past the end of released notes first.
std::pair<bool, bool> heard(Player& player) {
    static_cast<void>(render(player, 1000));
    return render(player).heard();
}

void midi(Player& player, std::initializer_list<int> bytes) {
    MidiMessage message;
    for (const int byte : bytes) {
        message.bytes.at(message.size++) = static_cast<std::uint8_t>(byte);
    }
    CHECK(player.send_midi(message));
}

std::size_t rising_edges(std::span<const float> samples) {
    std::size_t count = 0;
    for (std::size_t i = 1; i < samples.size(); ++i) {
        count += samples[i - 1] <= 0.0F && samples[i] > 0.0F ? 1U : 0U;
    }
    return count;
}

constexpr std::pair none{false, false};
constexpr std::pair first{true, false};
constexpr std::pair second{false, true};

} // namespace

TEST_CASE("a queue keeps its order between two threads") {
    engine::SpscQueue<int, 8> queue;
    int value = 0;
    CHECK_FALSE(queue.pop(value));
    for (int i = 0; i < 8; ++i) {
        CHECK(queue.push(i));
    }
    CHECK_FALSE(queue.push(8));
    CHECK(queue.size() == 8);
    for (int i = 0; i < 8; ++i) {
        CHECK(queue.pop(value));
        CHECK(value == i);
    }

    constexpr int count = 100000;
    std::thread producer([&] {
        for (int i = 0; i < count;) {
            if (queue.push(i)) {
                ++i;
            } else {
                std::this_thread::yield();
            }
        }
    });
    bool ordered = true;
    for (int i = 0; i < count;) {
        if (queue.pop(value)) {
            ordered = ordered && value == i;
            ++i;
        } else {
            std::this_thread::yield();
        }
    }
    producer.join();
    CHECK(ordered);
}

TEST_CASE("a player plays notes outside the patterns") {
    Player player(shared(instruments()), {});
    CHECK(heard(player) == none);
    const auto note = player.note_on(1, 60, 256);
    CHECK(note != 0);
    CHECK(heard(player) == first);
    const auto other = player.note_on(2, 60, 256);
    CHECK(other != note);
    CHECK(heard(player) == std::pair(true, true));
    player.note_off(1, note);
    CHECK(heard(player) == second);
    player.automate(2, 3, 0); // Panning.
    CHECK(heard(player) == first);
    player.silence();
    CHECK(heard(player) == none);
    // Nothing here can play, and nothing breaks.
    CHECK(player.note_on(1, 128, 256) == 0);
    player.note_on(0, 60, 256);
    player.note_on(99, 60, 256);
    player.note_off(99, 5);
    player.automate(99, 1, 0);
    player.automate(1, 200, 0);
    CHECK(heard(player) == none);
}

TEST_CASE("a player starts, stops and reports its position") {
    auto song = instruments();
    auto pattern = make_pattern(1, 8);
    tests::cell(pattern, 0, 0) = note(60, 1);
    place(song, std::move(pattern), 0);
    Player player(shared(std::move(song)), {});
    CHECK_FALSE(player.status().playing);
    CHECK(player.status().bpm == 125);
    player.play();
    static_cast<void>(render(player, 3 * 5292 + 100));
    CHECK(player.status().playing);
    CHECK(player.status().line == 3);
    player.stop();
    CHECK(heard(player) == none);
    CHECK_FALSE(player.status().playing);
    player.set_loop(true);
    player.play(7);
    static_cast<void>(render(player, 5292 + 100));
    CHECK(player.status().line == 0);
    CHECK(player.status().playing);
}

TEST_CASE("a player without audio keeps only the newest edit") {
    auto song = instruments();
    Player player(shared(song), {});
    for (int i = 0; i < 50; ++i) {
        song.bpm = 100 + i;
        player.set_project(shared(song));
    }
    CHECK_FALSE(player.settled());
    for (int i = 0; i < 3 && !player.settled(); ++i) {
        static_cast<void>(render(player, 1));
        player.poll();
    }
    CHECK(player.settled());
    CHECK(player.status().bpm == 149);

    bool full = false;
    for (int i = 0; i < 2000 && !full; ++i) {
        full = !player.stop();
    }
    CHECK(full);
    player.set_project(shared(song));
    player.set_midi_map({});
    static_cast<void>(render(player, 1));
    player.poll();
    // Edits that never arrive are freed with the player.
    player.set_project(shared(song));
}

TEST_CASE("MIDI notes go to the module of their channel") {
    Player player(shared(instruments()), {.sample_rate = 48000});
    midi(player, {0x90, 60, 100});
    CHECK(heard(player) == none); // Without a map.
    MidiMap map;
    map.add_notes(0, 1);
    map.add_notes(5, 2);
    player.set_midi_map(map);

    midi(player, {0x90, 57, 100});
    static_cast<void>(render(player, 1000));
    const auto sound = render(player, 48000);
    CHECK(sound.heard() == first);
    CHECK(std::abs(static_cast<int>(rising_edges(sound.left)) - 440) <= 2);
    midi(player, {0xE0, 0x7F, 0x7F}); // Up two semitones: 493.9 Hz.
    CHECK(std::abs(static_cast<int>(rising_edges(render(player, 48000).left)) - 494) <= 2);
    midi(player, {0x95, 69, 100});
    CHECK(heard(player) == std::pair(true, true));
    midi(player, {0x90, 57, 0}); // A note off too.
    CHECK(heard(player) == second);

    // A new map doesn't leave the note hanging.
    player.set_midi_map({});
    CHECK(heard(player) == second);
    midi(player, {0x85, 69, 64});
    CHECK(heard(player) == none);
}

TEST_CASE("several modules play the notes of one channel") {
    Player player(shared(instruments()), {.sample_rate = 48000});
    MidiMap map;
    CHECK(map.add_notes(0, 1));
    CHECK(map.add_notes(0, 2));
    CHECK(map.add_notes(0, 1)); // It is there already.
    CHECK(map.note_modules[0][2] == MidiMap::no_module);
    player.set_midi_map(map);
    midi(player, {0x90, 57, 100});
    CHECK(heard(player) == std::pair(true, true));
    midi(player, {0xE0, 0x7F, 0x7F}); // Both follow the pitch wheel.
    static_cast<void>(render(player, 4800));
    const auto bent = render(player, 48000);
    CHECK(rising_edges(bent.left) > 450);
    CHECK(rising_edges(bent.right) > 450);
    midi(player, {0xB0, 64, 127}); // The pedal holds both.
    midi(player, {0x80, 57, 0});
    CHECK(heard(player) == std::pair(true, true));
    midi(player, {0xB0, 64, 0});
    CHECK(heard(player) == none);

    // Notes end where they began, even if other modules play the channel meanwhile.
    midi(player, {0x90, 57, 100});
    MidiMap other;
    other.add_notes(0, 2);
    player.set_midi_map(other);
    midi(player, {0x80, 57, 0});
    CHECK(heard(player) == none);

    MidiMap full;
    for (std::uint32_t module = 1; module <= MidiMap::max_layers; ++module) {
        CHECK(full.add_notes(3, module));
    }
    CHECK_FALSE(full.add_notes(3, 99));
    CHECK(full.add_notes(4, 99));
    player.set_midi_map(full); // Most of these modules don't exist.
    midi(player, {0x93, 57, 100});
    midi(player, {0x94, 57, 100});
    CHECK(heard(player) == std::pair(true, true));
    midi(player, {0xB3, 123, 0});
    midi(player, {0xB4, 123, 0});
    CHECK(heard(player) == none);

    // More keys than there is room for: the first ones end, and none hangs.
    for (std::uint8_t channel = 0; channel < 4; ++channel) {
        for (std::uint8_t key = 0; key < 128; ++key) {
            midi(player, {static_cast<std::uint8_t>(0x90U | channel), key, 100});
            static_cast<void>(render(player, 1));
        }
    }
    for (std::uint8_t channel = 0; channel < 4; ++channel) {
        for (std::uint8_t key = 0; key < 128; ++key) {
            midi(player, {static_cast<std::uint8_t>(0x80U | channel), key, 0});
            static_cast<void>(render(player, 1));
        }
    }
    CHECK(heard(player) == none);
}

TEST_CASE("a note that sounds changes its pitch and volume") {
    Player player(shared(instruments()), {.sample_rate = 48000});
    const auto edges = [&] {
        static_cast<void>(render(player, 1000));
        return static_cast<int>(rising_edges(render(player, 48000).left));
    };
    const auto loudest = [&] {
        static_cast<void>(render(player, 4800));
        static_cast<void>(player.take_peaks());
        static_cast<void>(render(player, 4800));
        const auto peaks = player.take_peaks();
        return std::max(peaks.left, peaks.right);
    };
    const auto note = player.note_on(1, 57, 256, 128); // 440 Hz and half a semitone.
    CHECK(std::abs(edges() - 453) <= 2);
    player.bend_note(1, 57, -12 * 256, note);
    CHECK(std::abs(edges() - 220) <= 2);
    player.bend_note(1, 57, 0, note);
    CHECK(std::abs(edges() - 440) <= 2);
    const auto full = loudest();
    player.change_velocity(1, 64, note);
    const auto quiet = loudest();
    CHECK(quiet > 0);
    CHECK(quiet < full * 0.5F);
    // Neither concerns other notes or modules that aren't there.
    player.bend_note(99, 57, 0, note);
    player.change_velocity(99, 0, note);
    player.change_velocity(1, 0, note + 1);
    CHECK(loudest() == doctest::Approx(quiet));
    player.note_off(1, note);
    CHECK(heard(player) == none);
}

TEST_CASE("the sustain pedal and all notes off work") {
    Player player(shared(instruments()), {});
    MidiMap map;
    map.add_notes(1);
    player.set_midi_map(map);
    midi(player, {0xB0, 64, 127});
    midi(player, {0x90, 60, 100});
    midi(player, {0x80, 60, 0});
    CHECK(heard(player) == first);
    midi(player, {0xB0, 64, 0});
    CHECK(heard(player) == none);

    midi(player, {0x90, 60, 100});
    midi(player, {0x90, 60, 100}); // Twice the same key.
    midi(player, {0xB0, 64, 127});
    midi(player, {0xB0, 64, 0}); // Doesn't release a pressed key.
    CHECK(heard(player) == first);
    midi(player, {0xB0, 123, 0});
    CHECK(heard(player) == none);
}

TEST_CASE("MIDI controllers change module controllers") {
    Player player(shared(instruments()), {});
    MidiMap map;
    map.add_notes(1);
    map.controllers = {
        {.number = 7, .module = 1, .controller = 3},
        {.channel = 3, .number = 8, .module = 1, .controller = 3, .first = 0x8000, .last = 0}};
    player.set_midi_map(map);
    midi(player, {0x90, 60, 127});
    CHECK(heard(player) == first);
    midi(player, {0xB4, 7, 127});
    CHECK(heard(player) == second);
    midi(player, {0xB4, 8, 127}); // Not on this channel.
    CHECK(heard(player) == second);
    midi(player, {0xB3, 8, 127});
    CHECK(heard(player) == first);
    midi(player, {0xB3, 8, 0});
    CHECK(heard(player) == second);
}

namespace {

/// A song of 64 lines at 125 BPM, and another device that controls it. Time passes with the sound.
struct Synced {
    static constexpr std::uint32_t rate = 48000;
    static constexpr std::size_t block = 480; ///< 10 ms.

    explicit Synced(MidiMap::Sync sync, bool loop = false)
        : player(shared(song()), {.sample_rate = rate, .loop = loop}) {
        MidiMap map;
        map.sync = sync;
        player.set_midi_map(map);
    }
    static core::Project song() {
        auto result = instruments();
        place(result, make_pattern(1, 64), 0);
        return result;
    }
    void send(std::initializer_list<int> bytes) {
        MidiMessage message;
        for (const int byte : bytes) {
            message.bytes.at(message.size++) = static_cast<std::uint8_t>(byte);
        }
        message.time = static_cast<std::int64_t>(time);
        CHECK(player.send_midi(message));
    }
    /// Renders for some time. With a tempo, the device sends its clock.
    void pass(double seconds, double bpm = 0.0) {
        for (const double end = time + seconds * 1.0e9; time < end;) {
            const double interval = bpm > 0.0 ? 60.0e9 / 24 / bpm : 0.0;
            time += block * 1.0e9 / rate;
            while (bpm > 0.0 && next_clock <= time) {
                MidiMessage clock{{0xF8, 0, 0}, 1};
                // Up to 2 ms late, and the same in every run.
                clock.time = static_cast<std::int64_t>(next_clock) +
                             static_cast<std::int64_t>(random() % 2'000'000);
                CHECK(player.send_midi(clock));
                next_clock += interval;
                ++clocks;
            }
            std::array<float, block> left{};
            std::array<float, block> right{};
            player.render(left, right, static_cast<std::int64_t>(time));
        }
    }
    [[nodiscard]] std::int64_t line() const { return player.status().line; }
    [[nodiscard]] bool playing() const { return player.status().playing; }

    Player player;
    std::mt19937 random{1};
    double time = 5.0e9;
    double next_clock = 5.0e9;
    int clocks = 0;
};

} // namespace

TEST_CASE("another device starts, stops and moves the song") {
    Synced device({.transport = true, .position = true});
    device.send({0xFA});
    device.pass(1.21); // 0.12 seconds for each line.
    CHECK(device.playing());
    CHECK(device.line() == 10);
    device.send({0xFC});
    device.pass(0.1);
    CHECK_FALSE(device.playing());
    device.send({0xFB}); // Goes on with the line where it was.
    device.pass(0.13);
    CHECK(device.playing());
    CHECK(device.line() == 11);
    device.send({0xFB}); // Plays already.
    device.pass(0.12);
    CHECK(device.line() == 12);
    device.send({0xF2, 40, 0}); // In sixteenths, which are lines here.
    device.pass(0.01);
    CHECK(device.line() == 40);
    device.send({0xFC});
    device.send({0xF2, 20, 0});
    device.pass(0.1);
    CHECK_FALSE(device.playing());
    device.send({0xFB});
    device.pass(0.01);
    CHECK(device.line() == 20);
    device.send({0xF2, 0, 1}); // Line 128, after the end.
    device.pass(0.01);
    CHECK_FALSE(device.playing());
    device.send({0xFA});
    device.pass(0.01);
    CHECK(device.line() == 0);

    // Damaged messages do nothing.
    device.send({0xF2, 0x80, 0});
    device.send({0xF2, 9});
    device.send({0xF7});
    device.send({0xFF});
    device.pass(0.01);
    CHECK(device.playing());
    CHECK(device.line() == 0);

    Synced repeating({.transport = true, .position = true}, true);
    repeating.send({0xF2, 5, 1}); // Line 133.
    repeating.send({0xFB});
    repeating.pass(0.01);
    CHECK(repeating.line() == 5);
}

TEST_CASE("the song decides what another device can do") {
    Synced nothing({});
    nothing.send({0xFA});
    nothing.pass(0.5, 200);
    CHECK_FALSE(nothing.playing());
    CHECK(nothing.player.status().bpm == 125);
    CHECK_FALSE(nothing.player.status().follows_clock);
    nothing.player.play();
    nothing.send({0xF2, 40, 0});
    nothing.send({0xFC});
    nothing.pass(0.1, 200);
    CHECK(nothing.playing());
    CHECK(nothing.line() == 0);

    // What is recorded stays in order.
    Synced recording({.transport = true, .tempo = true, .position = true});
    recording.player.play();
    recording.player.record(1);
    recording.pass(1.0);
    recording.send({0xFA});
    recording.send({0xF2, 0, 0});
    recording.pass(0.1);
    CHECK(recording.line() > 7);
    recording.send({0xFC});
    recording.pass(0.1);
    CHECK_FALSE(recording.playing());
}

TEST_CASE("the song follows the clock of another device") {
    for (const double bpm : {30.0, 90.5, 125.0, 178.0, 400.0}) {
        CAPTURE(bpm);
        Synced device({.transport = true, .tempo = true}, true);
        device.pass(2.0, bpm);
        // Two clocks that are a beat apart can be 2 ms too close or too far.
        CHECK(std::abs(device.player.status().bpm - bpm) <= bpm * bpm / 30000 + 0.5);
        CHECK(device.player.status().follows_clock);
        // The next clock is the beginning. It comes up to an interval after the start.
        device.clocks = 0;
        device.send({0xFA});
        int worst = 0;
        std::int64_t before = 0;
        std::int64_t rounds = 0;
        for (int i = 0; i < 2000; ++i) {
            device.pass(0.01, bpm);
            rounds += device.line() < before ? 1 : 0;
            before = device.line();
            if (i > 1000) { // It has had time to catch up.
                const auto lines = rounds * 64 + device.line();
                const auto expected = (device.clocks - 1) / 6;
                worst = std::max(worst, std::abs(static_cast<int>(lines) - expected));
            }
        }
        CHECK(worst <= 1); // Only where the two are about to change.
        CHECK(device.clocks > 200);
    }
}

TEST_CASE("the song keeps its distance to the clock small") {
    // Measured by the engine itself, in ticks.
    auto song = std::make_shared<const core::Project>(Synced::song());
    engine::Engine engine(song, {.sample_rate = 48000, .loop = true});
    engine::MidiSync sync;
    const MidiMap::Sync all{.transport = true, .tempo = true, .position = true};
    constexpr std::int64_t interval = 20'000'000; // 125 BPM.
    std::array<float, 480> left{};
    std::array<float, 480> right{};
    std::int64_t time = 0;
    const auto clock = [&](std::int64_t at) {
        static_cast<void>(sync.handle({{0xF8, 0, 0}, 1, at}, all, false, engine));
    };
    const auto pass = [&](int blocks) {
        for (int i = 0; i < blocks; ++i) {
            if (time % interval == 0) {
                clock(time);
            }
            sync.update(time, all, engine);
            engine.render(left, right);
            time += interval / 2;
        }
    };
    pass(100);
    // The device begins half a tick after its message.
    pass(1);
    CHECK(sync.handle({{0xFA, 0, 0}, 1}, all, false, engine));
    const auto start = time + interval / 2;
    const auto distance = [&] {
        return static_cast<double>(time - start) / interval - engine.ticks_since_start();
    };
    pass(1);
    CHECK(std::abs(distance()) > 0.3);
    pass(2000);
    CHECK(std::abs(distance()) < 0.02);
}

TEST_CASE("a clock that stops or changes its tempo is handled") {
    Synced device({.tempo = true}, true);
    device.player.play();
    device.pass(2.0, 90);
    CHECK(std::abs(device.player.status().bpm - 90) <= 1);
    device.pass(0.5, 180); // Known after a few clocks.
    CHECK(std::abs(device.player.status().bpm - 180) <= 3);
    device.pass(3.0); // The song goes on without them.
    CHECK(device.playing());
    CHECK(std::abs(device.player.status().bpm - 180) <= 3);
    device.player.set_project(shared(Synced::song())); // Also after an edit.
    device.pass(0.1);
    CHECK(std::abs(device.player.status().bpm - 180) <= 3);
    device.player.stop();
    device.pass(0.1);
    CHECK(device.player.status().bpm == 125);
    CHECK_FALSE(device.player.status().follows_clock);
    // Too fast to be one, or without times.
    for (int i = 0; i < 100; ++i) {
        CHECK(device.player.send_midi({{0xF8, 0, 0}, 1}));
    }
    device.pass(0.1);
    CHECK(device.player.status().bpm == 125);
}

TEST_CASE("damaged MIDI messages are ignored") {
    Player player(shared(instruments()), {});
    MidiMap map;
    map.add_notes(1);
    player.set_midi_map(map);
    midi(player, {});
    midi(player, {0x90});
    midi(player, {0x90, 60});
    midi(player, {60, 60, 60});
    midi(player, {0x90, 200, 60});
    midi(player, {0x90, 60, 200});
    midi(player, {0xF8, 60, 60});
    CHECK(heard(player) == none);
    std::mt19937 random(1);
    for (int i = 0; i < 20000; ++i) {
        MidiMessage message;
        message.size = static_cast<std::uint8_t>(random() % 4);
        for (auto& byte : message.bytes) {
            byte = static_cast<std::uint8_t>(random() % 256);
        }
        static_cast<void>(player.send_midi(message));
        if (i % 100 == 0) {
            static_cast<void>(render(player, 64));
        }
    }
}

TEST_CASE("a player reports the peaks of its output once") {
    Player player(shared(instruments()), {});
    static_cast<void>(render(player, 1000));
    CHECK(player.take_peaks().left == 0.0F);
    player.note_on(1, 60, 256); // Only at the left.
    static_cast<void>(render(player, 1000));
    static_cast<void>(render(player, 1000));
    const auto peaks = player.take_peaks();
    CHECK(peaks.left > 0.01F);
    CHECK(peaks.right < peaks.left / 100);
    CHECK(player.take_peaks().left == 0.0F);
}

TEST_CASE("single modules are heard while they are watched") {
    using engine::Signals;
    auto song = instruments();
    song.modules.push_back(make_generator()); // It leads nowhere, so it doesn't run.
    const auto project = shared(song);
    const auto loudest = [](const Player& from, std::size_t module) {
        Signals::Wave wave{};
        from.read_wave(module, wave);
        float peak = 0.0F;
        for (const float point : wave) {
            peak = std::max(peak, std::fabs(point));
        }
        return peak;
    };
    Player player(project, {});
    player.note_on(1, 60, 256);
    static_cast<void>(render(player, 3000));
    CHECK(player.take_module_peak(1) == 0.0F); // Nobody has asked for it.
    CHECK(loudest(player, 1) == 0.0F);

    player.watch_modules(true);
    static_cast<void>(render(player, 3000));
    CHECK(player.take_module_peak(1) > 0.01F);
    CHECK(player.take_module_peak(1) == 0.0F);
    CHECK(player.take_module_peak(2) == 0.0F);
    CHECK(player.take_module_peak(3) == 0.0F);
    CHECK(player.take_module_peak(99999) == 0.0F);
    CHECK(player.take_module_peak(0) == doctest::Approx(player.take_peaks().left));
    CHECK(loudest(player, 1) > 0.01F);
    CHECK(loudest(player, 0) > 0.01F);
    CHECK(loudest(player, 2) == 0.0F);
    CHECK(loudest(player, 3) == 0.0F);
    CHECK(loudest(player, 99999) == 0.0F);

    // An edit doesn't interrupt it, and a module that is taken out of the sound falls silent.
    song.modules[1]->x = 5;
    player.set_project(shared(song));
    static_cast<void>(render(player, 1));
    CHECK(loudest(player, 1) > 0.01F);
    song.modules[0]->inputs = {2};
    player.set_project(shared(song));
    static_cast<void>(render(player, 64));
    CHECK(loudest(player, 1) == 0.0F);
    song.modules.resize(200);
    song.modules[199] = make_generator({128, 2, 0, 0, 0, 8, 0, 1});
    song.modules[0]->inputs = {199};
    player.set_project(shared(song));
    player.note_on(199, 60, 256);
    static_cast<void>(render(player, 3000));
    CHECK(loudest(player, 199) > 0.01F);

    // Neither the wave nor the sound depends on the size of the blocks.
    const auto reference = std::make_unique<Player>(project, engine::EngineConfig{}); // Large.
    reference->note_on(1, 60, 256);
    const auto output = render(*reference, 3000);
    Signals::Sound latest{};
    Signals::Sound side{};
    for (std::size_t i = 0; i < latest.size(); ++i) {
        const auto frame = 3000 - latest.size() + i;
        latest[i] = (output.left[frame] + output.right[frame]) / 2;
        side[i] = (output.right[frame] - output.left[frame]) / 2;
    }
    const auto wave_of = [&](std::span<const std::size_t> blocks) {
        Player other(project, {});
        other.watch_modules(true);
        other.note_on(1, 60, 256);
        std::size_t done = 0;
        for (std::size_t i = 0; done < 3000; ++i) {
            const auto frames = std::min(blocks[i % blocks.size()], 3000 - done);
            static_cast<void>(render(other, frames));
            done += frames;
        }
        Signals::Wave wave{};
        other.read_wave(1, wave);
        Signals::Sound sound{};
        other.read_sound(0, sound);
        CHECK((sound == latest)); // Slot 0 is the output.
        other.read_side(0, sound);
        CHECK((sound == side));
        other.read_sound(1, sound);
        CHECK(sound.back() != 0.0F);
        // The wave has every fourth frame of the sound. Frame 2996 is the last one that counts.
        for (std::size_t i = 0; i < Signals::points; ++i) {
            CHECK(wave[Signals::points - 1 - i] == sound[Signals::kept_frames - 4 - 4 * i]);
        }
        return wave;
    };
    const auto whole = wave_of(std::array<std::size_t, 1>{3000});
    CHECK((wave_of(std::array<std::size_t, 5>{1, 2, 7, 500, 3}) == whole));
    CHECK((wave_of(std::array<std::size_t, 1>{1}) == whole));
}

TEST_CASE("a player measures its modules") {
    Player player(shared(instruments()), {});
    player.note_on(1, 60, 256);
    static_cast<void>(render(player, 20000));
    auto load = player.load();
    CHECK(load.average > 0.0F);
    CHECK(load.peak > 0.0F);
    REQUIRE(load.modules.size() == 3);
    CHECK(load.modules[1] > 0.0F);
    CHECK(load.modules[1] <= load.average);
    load = player.load();
    CHECK(load.average == 0.0F);
    CHECK(load.peak == 0.0F);
    CHECK(load.modules[1] == 0.0F);
}

TEST_CASE("a song can be edited while another thread plays it") {
    auto song = random_song(5);
    Player player(shared(song), {.loop = true});
    MidiMap map;
    map.add_notes(1);
    map.controllers = {{.number = 1, .module = 1, .controller = 1}};
    map.sync = {.transport = true, .tempo = true, .position = true};
    player.set_midi_map(map);
    player.play();

    std::atomic<bool> done{false};
    std::size_t allocations = 0;
    bool finite = true;
    std::uint64_t frames = 0;
    std::thread audio([&] {
        std::array<float, 256> left{};
        std::array<float, 256> right{};
        while (!done) {
            const auto before = thread_allocation_count();
            player.render(left, right);
            allocations += thread_allocation_count() - before;
            frames += left.size();
            for (std::size_t i = 0; i < left.size(); ++i) {
                finite = finite && std::isfinite(left[i]) && std::isfinite(right[i]);
            }
        }
    });
    std::thread keyboard([&] {
        std::mt19937 random(2);
        while (!done) {
            constexpr std::array status{0x80, 0x90, 0x90, 0xB0, 0xE0, 0xF2,
                                        0xF8, 0xF8, 0xFA, 0xFB, 0xFC};
            MidiMessage message;
            message.time = Player::now();
            message.bytes = {static_cast<std::uint8_t>(status[random() % status.size()]),
                             static_cast<std::uint8_t>(random() % 128),
                             static_cast<std::uint8_t>(random() % 128)};
            message.size = 3;
            static_cast<void>(player.send_midi(message));
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
    });
    std::mt19937 random(1);
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    int edits = 0;
    int recorded = 0;
    for (; std::chrono::steady_clock::now() < end; ++edits) {
        edit_randomly(song, random);
        player.set_project(shared(song));
        if (edits % 7 == 0) {
            player.set_midi_map(map);
            static_cast<void>(player.load());
            static_cast<void>(player.status());
            player.watch_modules(edits % 8 != 0);
            static_cast<void>(player.take_module_peak(1));
            engine::Signals::Wave wave{};
            player.read_wave(1, wave);
            engine::Signals::Sound sound{};
            player.read_sound(1, sound);
            const auto note = player.note_on(1, 60, 200);
            player.note_off(1, note);
        }
        engine::Performed performed;
        while (player.next_performed(performed)) {
            ++recorded;
        }
        if (edits % 40 == 0) {
            player.record(edits % 80 == 0 ? 1 : 0);
            player.set_metronome(edits % 80 == 0 ? 4 : 0, 4);
        }
        if (edits % 100 == 0) {
            player.play(static_cast<std::int64_t>(random() % 64));
        }
    }
    done = true;
    audio.join();
    keyboard.join();
    CHECK(edits > 100);
    CHECK(recorded > 0);
    CHECK(frames > 0);
    CHECK(allocations == 0);
    CHECK(finite);
}

TEST_CASE("a player repeats one pattern and reports it") {
    auto song = tests::make_song({tests::make_output({1}), tests::make_generator()});
    tests::place(song, tests::make_pattern(1, 4), 0);
    tests::place(song, tests::make_pattern(1, 4), 100);
    engine::Player player(std::make_shared<const core::Project>(song), {.sample_rate = 48000});
    std::vector<float> left(3000);
    std::vector<float> right(3000);
    const auto advance = [&](int blocks) {
        for (int i = 0; i < blocks; ++i) {
            player.render(left, right);
        }
        return player.status();
    };
    CHECK(player.set_next_pattern(1)); // Nothing plays alone.
    CHECK_FALSE(advance(1).pattern);
    CHECK(player.play_pattern(1));
    auto status = advance(1);
    CHECK(status.playing);
    CHECK(status.pattern == 1);
    CHECK(status.line == 100);
    status = advance(20); // Longer than the pattern.
    CHECK(status.playing);
    CHECK(status.line >= 100);
    CHECK(player.set_next_pattern(0));
    status = advance(12);
    CHECK(status.pattern == 0);
    CHECK(status.line < 4);
    CHECK(player.play(0));
    CHECK_FALSE(advance(1).pattern);
}
