// The ADSR. The expected numbers are those of SunVox 2.1.4d, with the settings named; see
// docs/adsr.md.

#include "modules/registry.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <ostream> // doctest prints strings with it.
#include <utility>
#include <vector>

using namespace tracker::modules;

namespace {

enum : std::uint16_t {
    volume,
    attack,
    decay,
    sustain_level,
    release,
    attack_curve,
    decay_curve,
    release_curve,
    sustain,
    pedal,
    state,
    on_note_on,
    on_note_off,
    mode,
    smooth
};

using Settings = std::vector<std::pair<std::uint16_t, std::int32_t>>;

Event change(std::uint32_t offset, std::uint16_t controller, std::int32_t value) {
    return {
        .type = EventType::controller, .controller = controller, .offset = offset, .value = value};
}
Event on(std::uint32_t offset, NoteId note, std::uint64_t lane = 0) {
    return {.type = EventType::note_on,
            .offset = offset,
            .velocity = max_velocity,
            .note = note,
            .lane = lane};
}
Event off(std::uint32_t offset, NoteId note) {
    return {.type = EventType::note_off, .offset = offset, .note = note};
}

struct Bench {
    /// No smoothing unless `settings` ask for it, and times of 1000 ms, or 44100 frames.
    explicit Bench(const Settings& settings) : module(create_from_sunvox_type("ADSR")) {
        REQUIRE(module);
        for (const std::uint16_t time : {attack, decay, release}) {
            module->set_controller(time, 1000);
        }
        module->set_controller(smooth, 0);
        for (const auto& [index, value] : settings) {
            module->set_controller(index, value);
        }
        module->prepare({.sample_rate = 44100, .max_frames = 200000, .noise = nullptr});
    }

    /// The left channel, for an input of 0.5 and 0.25.
    std::vector<float> run(std::uint32_t frames, const std::vector<Event>& events) {
        const std::vector<float> left(frames, 0.5F);
        const std::vector<float> right(frames, 0.25F);
        std::vector<float> output(frames);
        other.assign(frames, 0.0F);
        const auto channels = module->process({.frames = frames,
                                               .inputs = {left.data(), right.data()},
                                               .outputs = {output.data(), other.data()},
                                               .events = events});
        CHECK((channels == 0 || channels == 2));
        silent = channels == 0;
        return output;
    }

    std::unique_ptr<Module> module;
    std::vector<float> other; ///< The right channel.
    bool silent = false;
};

/// The levels at some frames, from 0 to 32768.
std::vector<double> levels(const Settings& settings, const std::vector<Event>& events,
                           const std::vector<std::uint32_t>& frames) {
    Bench bench(settings);
    const auto sound = bench.run(frames.back() + 1, events);
    std::vector<double> result;
    for (const auto frame : frames) {
        result.push_back(sound[frame] * 32768.0);
    }
    return result;
}

using Levels = std::vector<double>;

} // namespace

TEST_CASE("an ADSR rises, falls to its sustain level, and fades out") {
    Bench bench({{attack, 100}, {decay, 100}, {release, 100}});
    const auto sound = bench.run(30000, {on(0, 1), off(20000, 1)});
    const auto at = [&](std::size_t frame) { return sound[frame] * 32768.0; };
    CHECK(at(0) == 7.0);
    CHECK(at(1) == 14.0);
    CHECK(at(2) == 22.0);
    CHECK(at(4410) == 32768.0);
    CHECK(at(8820) == 16384.0);
    CHECK(at(19999) == 16384.0);
    CHECK(at(20000) == 16380.0);
    CHECK(at(20001) == 16376.5);
    CHECK(at(24408) > 0.0);
    CHECK(at(24410) == 0.0);
    CHECK(bench.other == sound);
    CHECK(bench.module->controller(state) == 0);
    static_cast<void>(bench.run(100, {}));
    CHECK(bench.silent);
}

TEST_CASE("an ADSR has twelve curves") {
    // At a tenth, a quarter, a half and nine tenths of the attack.
    const std::array<std::array<double, 4>, 12> expected{{{0.1000, 0.2500, 0.5000, 0.9000},
                                                          {0.0100, 0.0625, 0.2500, 0.8099},
                                                          {0.0001, 0.0039, 0.0625, 0.6559},
                                                          {0.1900, 0.4375, 0.7500, 0.9900},
                                                          {0.3440, 0.6836, 0.9375, 0.9999},
                                                          {0.0244, 0.1464, 0.5000, 0.9755},
                                                          {1.0000, 1.0000, 1.0000, 1.0000},
                                                          {1.0000, 1.0000, 1.0000, 1.0000},
                                                          {0.0000, 0.0000, 0.5000, 0.5000},
                                                          {0.0000, 0.2500, 0.5000, 0.7500},
                                                          {0.0000, 0.2500, 0.5000, 0.8750},
                                                          {0.0625, 0.2500, 0.5000, 0.8750}}};
    for (std::int32_t curve = 0; curve < 12; ++curve) {
        CAPTURE(curve);
        const auto found = levels({{attack_curve, curve}}, {on(0, 1)}, {4410, 11025, 22050, 39690});
        for (std::size_t i = 0; i < found.size(); ++i) {
            CHECK(found[i] / 32768.0 ==
                  doctest::Approx(expected[static_cast<std::size_t>(curve)][i]).epsilon(0.001));
        }
    }
    // Decay and release go through them backwards.
    const Settings settings{{attack, 0}, {decay_curve, 1}, {release_curve, 3}};
    const auto down = levels(settings, {on(0, 1), off(50000, 1)}, {22050, 50000 + 22050});
    CHECK(down[0] / 32768.0 == doctest::Approx(0.625).epsilon(0.001));
    CHECK(down[1] / 32768.0 == doctest::Approx(0.375).epsilon(0.001));
}

TEST_CASE("a release in the attack of an ADSR multiplies what goes on rising") {
    const auto found = levels({}, {on(0, 1), off(11025, 1)}, {11024, 13230, 22050, 33075, 55200});
    CHECK(found[1] / 32768.0 == doctest::Approx(0.3 * 0.95).epsilon(0.001));
    CHECK(found[2] / 32768.0 == doctest::Approx(0.5 * 0.75).epsilon(0.001));
    CHECK(found[3] / 32768.0 == doctest::Approx(0.75 * 0.5).epsilon(0.001));
    CHECK(found[4] == 0.0);
}

TEST_CASE("an ADSR can leave out the sustain, or start again") {
    // Times of 44 frames. The last frames of a repetition are those of SunVox.
    Bench once({{attack, 1}, {decay, 1}, {release, 1}, {sustain_level, 8192}, {sustain, 0}});
    const auto single = once.run(300, {on(0, 1)});
    CHECK(single[44] == 1.0F);
    CHECK(single[89] == 0.25F);
    CHECK(single[90] == doctest::Approx(0.2443).epsilon(0.001));
    CHECK(std::all_of(single.begin() + 134, single.end(), [](float x) { return x == 0.0F; }));
    CHECK(once.module->controller(state) == 1);

    Bench again({{attack, 1}, {decay, 1}, {release, 1}, {sustain_level, 8192}, {sustain, 2}});
    const auto repeated = again.run(300, {on(0, 1), off(200, 1)});
    CHECK(repeated[134] == repeated[0]);
    CHECK(repeated[134 + 44] == 1.0F);
    CHECK(repeated[299] == 0.0F);

    // Without any length, a repetition still takes three frames.
    Bench shortest({{attack, 0}, {decay, 0}, {release, 0}, {sustain_level, 8192}, {sustain, 2}});
    CHECK(shortest.run(7, {on(0, 1)}) ==
          std::vector<float>{0.25F, 0.25F, 0.0F, 0.25F, 0.25F, 0.0F, 0.25F});
}

TEST_CASE("notes start and stop an ADSR") {
    const auto state_after = [](const Settings& settings, const std::vector<Event>& events) {
        Bench bench(settings);
        static_cast<void>(bench.run(1000, events));
        return bench.module->controller(state);
    };
    const std::vector<Event> two{on(0, 1, 1), on(100, 2, 2), off(200, 1)};
    CHECK(state_after({}, two) == 1);
    CHECK(state_after({{on_note_off, 2}}, two) == 0);
    CHECK(state_after({{on_note_off, 0}}, {on(0, 1), off(200, 1)}) == 1);
    CHECK(state_after({{on_note_on, 0}}, two) == 0);
    CHECK(state_after({}, {on(0, 1), off(200, 7)}) == 1);
    CHECK(state_after({}, {on(0, 1), {.type = EventType::all_notes_off, .offset = 200}}) == 0);

    // A second note starts it again only with "start".
    CHECK(levels({}, two, {150})[0] == levels({}, {on(0, 1)}, {150})[0]);
    CHECK(levels({{on_note_on, 2}}, two, {150})[0] == levels({}, {on(0, 1)}, {50})[0]);

    // A note that follows on the same track is a first one, and the end of the old one is ignored.
    const std::vector<Event> follows{on(0, 1), off(500, 1), on(500, 2)};
    CHECK(levels({}, follows, {600})[0] == levels({}, {on(0, 1)}, {100})[0]);
    CHECK(state_after({{on_note_on, 0}, {state, 1}}, follows) == 1);
    CHECK(state_after({{on_note_on, 0}, {state, 1}}, {on(0, 1, 1), off(500, 1), on(500, 2, 2)}) ==
          0);
}

TEST_CASE("the pedal of an ADSR delays the release") {
    const Settings settings{{attack, 0}, {decay, 0}, {pedal, 1}};
    const auto found = levels(settings, {on(0, 1), off(1000, 1), change(10000, pedal, 0)},
                              {5000, 9999, 10000 + 22050});
    CHECK(found[0] == 16384.0);
    CHECK(found[1] == 16384.0);
    CHECK(found[2] == doctest::Approx(8192.0).epsilon(0.001));
}

TEST_CASE("an ADSR plays from the start if its state says so") {
    const Settings settings{{state, 1}};
    const auto plain = levels({}, {on(0, 1)}, {500});
    CHECK(levels(settings, {}, {500}) == plain);
    // Also after everything was stopped. Notes don't leave it running, though.
    CHECK(levels(settings, {{.type = EventType::stop, .offset = 300}}, {800}) == plain);
    CHECK(levels({}, {on(0, 1), {.type = EventType::stop, .offset = 300}}, {800})[0] == 0.0);
    // Setting it again only counts once the envelope has ended.
    CHECK(levels(settings, {change(200, state, 1)}, {500}) == plain);
    const Settings one_shot{{state, 1}, {sustain, 0}, {decay, 0}, {release, 0}};
    CHECK(levels(one_shot, {change(50000, state, 1)}, {50500}) == plain);
}

TEST_CASE("an ADSR changes the level of its input") {
    const Settings settings{{attack, 0}, {decay, 0}};
    Bench mono(settings);
    mono.module->set_controller(mode, 1);
    CHECK(mono.run(10, {on(0, 1)})[5] == 0.25F);
    CHECK(mono.other[5] == 0.25F);
    Bench stereo(settings);
    stereo.module->set_controller(mode, 2);
    CHECK(stereo.run(10, {on(0, 1)})[5] == 0.25F);
    CHECK(stereo.other[5] == 0.125F);
}

TEST_CASE("an ADSR can start again without a jump") {
    const auto restart = [](std::int32_t smoothness, std::int32_t curve = 0) {
        return levels({{decay, 0},
                       {sustain_level, 20000},
                       {attack_curve, curve},
                       {on_note_on, 2},
                       {smooth, smoothness}},
                      {on(0, 1, 1), on(50000, 2, 2)}, {49999, 50000, 50001, 50002, 50003});
    };
    CHECK(restart(0) == Levels{20000, 0, 1, 2, 2});
    CHECK(restart(3) == restart(0));
    // The old level fades out beside the new attack, or the attack goes on from there.
    CHECK(restart(1) == Levels{20000, 19998, 19998, 19997, 19996});
    CHECK(restart(2) == Levels{20000, 20000, 20001, 20002, 20002});
    CHECK(restart(2, 1) == Levels{20000, 20000, 20001, 20003, 20003});
    CHECK(restart(2, 2) == Levels{20000, 19998, 20001, 20004, 20004});
    CHECK(restart(2, 3) == Levels{20000, 20000, 20001, 20002, 20002});
    CHECK(restart(2, 4) == Levels{20000, 20000, 20001, 20003, 20003});
    CHECK(restart(2, 5) == Levels{20000, 19999, 20001, 20002, 20002});
    CHECK(restart(2, 6) == Levels{20000, 32768, 32768, 32768, 32768});
    CHECK(restart(2, 7) == Levels{20000, 20000, 20032, 20064, 20064});
    CHECK(restart(2, 11) == Levels{20000, 18432, 18432, 18432, 18432});
}

TEST_CASE("an ADSR smooths its volume if asked") {
    const auto after = [](std::int32_t smoothness) {
        return levels({{attack, 0}, {sustain_level, 32768}, {smooth, smoothness}},
                      {on(0, 1), change(3000, volume, 0)}, {2999, 3000, 3001, 3002, 3100, 4500});
    };
    CHECK(after(0) == Levels{32768, 0, 0, 0, 0, 0});
    for (const std::int32_t smoothness : {1, 2, 3}) {
        const auto found = after(smoothness);
        CHECK(found[1] == doctest::Approx(32761.441).epsilon(1e-6));
        CHECK(found[2] == doctest::Approx(32748.512).epsilon(1e-6));
        CHECK(found[3] == doctest::Approx(32729.39).epsilon(1e-6));
        CHECK(found[4] > 1000.0);
        CHECK(found[5] == 0.0);
    }
}
