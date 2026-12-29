#include "engine/module_factory.h"
#include "formats/sunvox_import.h"
#include "modules/frequency.h"
#include "modules/generator.h"
#include "modules/registry.h"
#include "tests/sunvox_builder.h"

#include <doctest/doctest.h>

#include <ostream> // doctest prints strings with it.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <span>
#include <string>
#include <vector>

using namespace tracker::modules;

namespace {

struct Rendered {
    unsigned channels = 0;
    std::vector<float> left;
    std::vector<float> right;
};

Rendered render(Generator& generator, std::uint32_t frames, const std::vector<Event>& events = {},
                const std::vector<float>& input = {}) {
    Rendered result;
    result.left.resize(frames);
    result.right.resize(frames);
    auto in = input;
    in.resize(frames);
    result.channels = generator.process({.frames = frames,
                                         .inputs = {in.data(), in.data()},
                                         .outputs = {result.left.data(), result.right.data()},
                                         .events = events});
    return result;
}

Event note_on(NoteId note, std::int32_t pitch = 15360, std::uint32_t offset = 0) {
    return {.type = EventType::note_on,
            .offset = offset,
            .value = pitch,
            .velocity = max_velocity,
            .note = note};
}

void prepare(Generator& generator, std::uint32_t smoothing = 0) {
    generator.prepare(
        {.sample_rate = 44100, .max_frames = 4096, .smoothing_frames = smoothing, .noise = {}});
}

float largest(const std::vector<float>& samples) {
    float result = 0.0F;
    for (const float sample : samples) {
        result = std::max(result, std::fabs(sample));
    }
    return result;
}

} // namespace

TEST_CASE("pitch values convert to phase steps") {
    CHECK(steps_per_second(0) == 535232);
    CHECK(steps_per_second(1) == 534749);
    CHECK(steps_per_second(767) == 267857);
    CHECK(steps_per_second(768) == 267616);
    CHECK(steps_per_second(-768) == 1070464);
    CHECK(steps_per_second(7680) == 522);
    CHECK(steps_per_second(9 * 768 + 7680) == 1); // Far below the lowest note.
    // Outside the range, and with a remainder that shows the 14-bit fraction.
    CHECK(steps_per_second(std::numeric_limits<std::int32_t>::max()) == 0);
    CHECK(steps_per_second(std::numeric_limits<std::int32_t>::min()) == 535232U << 11U);
    CHECK(phase_step(0, 44100) == (12ULL << 16U | ((6032ULL << 14U) / 44100 << 2U)));
}

TEST_CASE("controllers scale automation") {
    constexpr ControllerInfo level{
        .id = "", .name = "", .unit = "", .min = 10, .max = 266, .scaling = Scaling::level};
    CHECK(level.from_automation(0) == 10);
    CHECK(level.from_automation(0x4000) == 138);
    CHECK(level.from_automation(0x8000) == 266);
    CHECK(level.from_automation(0xFFFF) == 266);
    constexpr ControllerInfo numeric{
        .id = "", .name = "", .unit = "", .min = 1, .max = 16, .scaling = Scaling::numeric};
    CHECK(numeric.from_automation(0) == 1);
    CHECK(numeric.from_automation(7) == 7);
    CHECK(numeric.from_automation(0x8000) == 16);
}

TEST_CASE("the registry knows the Generator") {
    const auto module = create_from_sunvox_type("Generator");
    REQUIRE(module);
    CHECK(module->descriptor().id == "generator");
    CHECK(module->controllers().size() == Generator::controller_count);
    for (std::size_t i = 0; i < module->controllers().size(); ++i) {
        CHECK(module->controllers()[i].sunvox_number == (i < Generator::old_times ? i + 1 : 0));
        CHECK(module->controller(i) == module->controllers()[i].initial);
    }
    CHECK_FALSE(create_from_sunvox_type("Nothing"));
    CHECK_FALSE(create_from_sunvox_type(""));
}

TEST_CASE("the Generator is silent without notes") {
    Generator generator;
    prepare(generator);
    CHECK(render(generator, 64).channels == 0);
    CHECK(render(generator, 0, {note_on(1)}).channels == 0); // Only takes the event.
    CHECK(render(generator, 64).channels == 2);
}

TEST_CASE("Generator events take effect at their frame") {
    Generator generator;
    prepare(generator);
    const auto sound =
        render(generator, 100,
               {note_on(1, 15360, 10), {.type = EventType::note_off, .offset = 60, .note = 1}});
    CHECK(std::all_of(sound.left.begin(), sound.left.begin() + 10, [](float s) { return s == 0; }));
    CHECK(sound.left[12] != 0.0F);
    CHECK(sound.left[59] != 0.0F);
    CHECK(std::all_of(sound.left.begin() + 60, sound.left.end(), [](float s) { return s == 0; }));
}

TEST_CASE("the Generator plays the right frequency") {
    // Zero-based note 57 is about 440 Hz: 16.3339 Hz * 2^(57/12). The saw sounds an octave higher.
    const auto cycles = [](Generator::Waveform waveform) {
        Generator generator;
        generator.set_controller(Generator::waveform, waveform);
        prepare(generator);
        const auto sound = render(generator, 44100, {note_on(1, pitch_base - 57 * 256)});
        int jumps = 0;
        for (std::size_t i = 1; i < sound.left.size(); ++i) {
            jumps += sound.left[i] > sound.left[i - 1] ? 1 : 0;
        }
        return jumps;
    };
    CHECK(std::abs(cycles(Generator::square) - 440) <= 2);
    CHECK(std::abs(cycles(Generator::saw) - 880) <= 2);
}

TEST_CASE("the Generator ignores events for notes it doesn't play") {
    Generator generator;
    prepare(generator);
    static_cast<void>(render(generator, 0, {note_on(1)}));
    static_cast<void>(render(generator, 0,
                             {{.type = EventType::note_off, .note = 2},
                              {.type = EventType::note_off, .note = 0},
                              {.type = EventType::velocity, .velocity = 0, .note = 2}}));
    CHECK(largest(render(generator, 500).left) > 0.4F);
}

TEST_CASE("the Generator reuses voices when it runs out") {
    Generator generator;
    generator.set_controller(Generator::polyphony, 2);
    prepare(generator);
    static_cast<void>(render(generator, 0, {note_on(1), note_on(2), note_on(3)}));
    // Two voices of the same pitch add up; one was replaced.
    CHECK(largest(render(generator, 500).left) == doctest::Approx(1.0F).epsilon(0.05));
    static_cast<void>(render(generator, 0, {{.type = EventType::stop}}));
    CHECK(render(generator, 500).channels == 0);
}

TEST_CASE("Generator volume changes are smoothed if asked") {
    const auto play = [](std::uint32_t smoothing) {
        Generator generator;
        generator.set_controller(Generator::waveform, Generator::square);
        prepare(generator, smoothing);
        const Event quieter{.type = EventType::controller,
                            .controller = Generator::volume,
                            .offset = 50,
                            .value = 0};
        return render(generator, 200, {note_on(1, pitch_base), quieter}).left;
    };
    const auto stepped = play(0);
    CHECK(std::fabs(stepped[49]) > 0.4F);
    CHECK(stepped[50] == 0.0F);
    const auto smooth = play(100);
    CHECK(smooth[49] == stepped[49]);
    CHECK(std::fabs(smooth[100]) == doctest::Approx(0.245F).epsilon(0.02));
    CHECK(smooth[149] == 0.0F);
}

TEST_CASE("the Generator survives invalid input and controller values") {
    Generator generator;
    generator.set_controller(Generator::polyphony, -5);
    generator.set_controller(Generator::modulation, 1000);
    generator.set_controller(99, 1);
    CHECK(generator.controller(Generator::polyphony) == 1);
    CHECK(generator.controller(Generator::modulation) == 256);
    CHECK(generator.controller(99) == 0);
    prepare(generator);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float infinity = std::numeric_limits<float>::infinity();
    const auto sound =
        render(generator, 6, {note_on(1)}, {nan, infinity, -infinity, 1e30F, -1.0F, 1.0F});
    for (const float sample : sound.left) {
        CHECK(std::isfinite(sample));
    }
}

// The figures below are those of SunVox 2.1.4d; docs/generator.md says how they were measured.

TEST_CASE("the waveforms of the Generator are those of SunVox") {
    struct Wave {
        Generator::Waveform waveform;
        std::array<double, 6> expected;
    };
    constexpr std::array waves{
        Wave{Generator::square, {-0.99997, 0.99997, 0.99997, 0.99997, 0.99997, 0.99997}},
        Wave{Generator::sine, {0.22924, 0.63953, 0.99884, 0.13434, -0.71066, -0.98953}},
        Wave{Generator::half_sine, {0.22924, 0.63953, 0.99884, 0.13434, 0.0, 0.0}},
        Wave{Generator::absolute_sine, {0.22924, 0.63953, 0.99884, 0.13434, 0.71066, 0.98953}},
        Wave{Generator::pulse_sine, {0.22924, 0.0, 0.0, 0.0, 0.0, 0.0}}};
    constexpr std::array<std::size_t, 6> frames{100, 300, 700, 1300, 1700, 2100};
    for (const auto& wave : waves) {
        CAPTURE(static_cast<int>(wave.waveform));
        Generator generator;
        generator.set_controller(Generator::volume, 256);
        generator.set_controller(Generator::waveform, wave.waveform);
        generator.set_controller(Generator::duty_cycle, 200);
        prepare(generator);
        const auto sound = render(generator, 2200, {note_on(1, pitch_base)}).left;
        for (std::size_t i = 0; i < frames.size(); ++i) {
            CAPTURE(frames[i]);
            CHECK(std::abs(static_cast<double>(sound[frames[i]]) - wave.expected[i]) < 1.0e-5);
        }
    }
}

TEST_CASE("the envelope of the Generator has the times of SunVox") {
    // The square of the lowest note stays at one end for longer than this.
    const auto play = [](std::int32_t attack, std::int32_t release) {
        Generator generator;
        generator.set_controller(Generator::volume, 256);
        generator.set_controller(Generator::waveform, Generator::square);
        generator.set_controller(Generator::duty_cycle, 1022);
        generator.set_controller(Generator::attack, attack);
        generator.set_controller(Generator::release, release);
        prepare(generator);
        auto sound = render(generator, 2000,
                            {note_on(1, pitch_base),
                             {.type = EventType::note_off, .offset = 1000, .note = 1}})
                         .left;
        for (auto& sample : sound) {
            sample = -sample;
        }
        return sound;
    };
    const auto near = [](float value, double expected) {
        return std::abs(static_cast<double>(value) - expected) < 1.0e-6;
    };
    const auto rising = play(3, 0);
    CHECK(near(rising[0], 0.0));
    CHECK(near(rising[1], 0.0019225));
    CHECK(near(rising[100], 0.1937807));
    CHECK(near(rising[500], 0.9689341));
    CHECK(near(rising[517], 0.9999695));
    const auto slower = play(10, 0);
    CHECK(near(slower[1], 0.0005798));
    CHECK(near(slower[517], 0.3002228));
    const auto falling = play(0, 3);
    CHECK(near(falling[1000], 0.9999695));
    CHECK(near(falling[1001], 0.9980164));
    CHECK(near(falling[1100], 0.8061582));
    CHECK(near(falling[1515], 0.0019225));
    CHECK(falling[1516] == 0.0F);
}

TEST_CASE("a Generator without a free voice takes a released one first") {
    // Each note has a level of its own, so the sum tells which ones play.
    const auto level = [](const std::vector<Event>& events, bool old = false) {
        Generator generator;
        generator.set_controller(Generator::old_voices, old ? 1 : 0);
        generator.set_controller(Generator::volume, 256);
        generator.set_controller(Generator::waveform, Generator::square);
        generator.set_controller(Generator::release, 512);
        generator.set_controller(Generator::polyphony, 3);
        prepare(generator);
        static_cast<void>(render(generator, 0, events));
        return static_cast<int>(std::lround(render(generator, 1).left[0] * -256.0F));
    };
    const auto on = [](NoteId note) {
        auto event = note_on(note, pitch_base);
        event.velocity = 1 << note;
        return event;
    };
    const auto off = [](NoteId note) { return Event{.type = EventType::note_off, .note = note}; };
    CHECK(level({on(1), on(2), on(3), on(4)}) == 4 + 8 + 16);
    CHECK(level({on(1), on(2), on(3), off(2), on(4)}) == 2 + 8 + 16);
    CHECK(level({on(1), on(2), on(3), off(3), on(4)}) == 2 + 4 + 16);
    CHECK(level({on(1), on(2), on(3), off(3), off(2), on(4), on(5)}) == 2 + 16 + 32);
    CHECK(level({on(1), on(2), on(3), off(3), on(4)}, true) == 4 + 8 + 16); // Before 2.1.3.
}

TEST_CASE("modulation doesn't change the level of the Generator's square") {
    Generator generator;
    generator.set_controller(Generator::volume, 64);
    generator.set_controller(Generator::waveform, Generator::square);
    generator.set_controller(Generator::modulation, 256);
    prepare(generator);
    CHECK(render(generator, 20, {note_on(1, pitch_base)}).left[10] == doctest::Approx(-0.2499924));
}

TEST_CASE("the Generator plays the waveform in its data") {
    std::vector<std::byte> drawing;
    for (int i = 0; i < 32; ++i) {
        drawing.push_back(static_cast<std::byte>(i == 1 ? 0x80 : i * 4));
    }
    const auto first = [](std::span<const std::byte> bytes, std::size_t problems) {
        Generator generator;
        std::vector<std::string> issues;
        const DataBlock block{0, bytes};
        generator.load_data({&block, 1}, issues);
        CHECK(issues.size() == problems);
        generator.set_controller(Generator::volume, 256);
        generator.set_controller(Generator::waveform, Generator::drawn);
        prepare(generator);
        return render(generator, 1, {note_on(1)}).left[0];
    };
    CHECK(first(drawing, 0) == -1.0F); // A note begins with the second value.
    CHECK(first(std::span(drawing).first(31), 1) == -100.0F / 128.0F);
    CHECK(first({}, 0) == -100.0F / 128.0F);
}

TEST_CASE("the Generators of old songs behave as they did then") {
    const auto options = [](std::int32_t version) {
        const auto song = tracker::formats::import_sunvox(tracker::tests::SunvoxBuilder()
                                                              .chunk("SVOX")
                                                              .values("BVER", {version})
                                                              .values("SFFF", {8})
                                                              .text("STYP", "Generator")
                                                              .chunk("SEND")
                                                              .file());
        REQUIRE(song.value);
        const auto& module = *song.value->modules.at(0);
        std::vector<std::int32_t> values;
        for (std::size_t i = Generator::old_times; i < Generator::controller_count; ++i) {
            values.push_back(tracker::engine::stored_value(module, Generator::controller_info[i]));
        }
        return values;
    };
    using Values = std::vector<std::int32_t>;
    CHECK(options(0x103) == Values{1, 1, 1, 1});
    CHECK(options(0x01000000) == Values{1, 1, 1, 0});
    CHECK(options(0x010905FF) == Values{1, 1, 1, 0});
    CHECK(options(0x01090600) == Values{0, 1, 1, 0});
    CHECK(options(0x02000004) == Values{0, 1, 1, 0});
    CHECK(options(0x02000005) == Values{0, 0, 1, 0});
    CHECK(options(0x02010300) == Values{0, 0, 1, 0});
    CHECK(options(0x02010301) == Values{0, 0, 0, 0});

    // The figures are SunVox's, for a song of version 1.9.
    Generator generator;
    generator.set_controller(Generator::old_times, 1);
    generator.set_controller(Generator::old_square, 1);
    generator.set_controller(Generator::volume, 256);
    generator.set_controller(Generator::waveform, Generator::square);
    generator.set_controller(Generator::duty_cycle, 1022);
    generator.set_controller(Generator::attack, 10);
    prepare(generator);
    const auto rising = render(generator, 1001, {note_on(1, pitch_base)}).left;
    CHECK(rising[1] == doctest::Approx(-0.00097653));
    CHECK(rising[1000] == doctest::Approx(-0.9765327));
    static_cast<void>(render(generator, 0, {{.type = EventType::stop}}));
    generator.set_controller(Generator::volume, 64);
    generator.set_controller(Generator::attack, 0);
    generator.set_controller(Generator::modulation, 256);
    CHECK(render(generator, 20, {note_on(1, pitch_base)}).left[10] ==
          doctest::Approx(-0.062498093));
}

TEST_CASE("an offset sets the phase of a Generator") {
    // An eighth of a cycle is where notes begin.
    const auto sound = [](std::int32_t wave, std::int32_t offset) {
        Generator generator;
        generator.set_controller(Generator::waveform, wave);
        prepare(generator);
        std::vector<Event> events{note_on(1)};
        if (offset >= 0) {
            events.push_back({.type = EventType::relative_offset, .value = offset, .note = 1});
        }
        return render(generator, 2000, events).left;
    };
    for (const auto wave : {Generator::square, Generator::sine, Generator::half_sine}) {
        CHECK((sound(wave, 0x1000) == sound(wave, -1)));
        CHECK((sound(wave, 0x3000) != sound(wave, -1)));
        CHECK((sound(wave, 0x8000) == sound(wave, 0)));
    }
    // These repeat after half a cycle, and an offset is a part of that.
    for (const auto wave : {Generator::triangle, Generator::saw, Generator::absolute_sine}) {
        CHECK((sound(wave, 0x2000) == sound(wave, -1)));
        CHECK((sound(wave, 0x1000) != sound(wave, -1)));
    }
    CHECK((sound(Generator::drawn, 0x1000) != sound(Generator::drawn, 0)));
}
