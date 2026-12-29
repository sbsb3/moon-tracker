// The parts of Delay and Echo that SunVox 1.3b didn't have. The numbers come from SunVox 2.1.4d;
// docs/effect-modules.md and docs/event-modules.md say how they were measured.

#include "editor/module_tools.h"
#include "editor/module_types.h"
#include "engine/engine.h"
#include "engine/module_factory.h"
#include "modules/event_delay.h"
#include "tests/event_recorder.h"
#include "tests/metamodule_data.h"
#include "tests/song_writer.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <ostream> // doctest prints strings with it.
#include <string_view>
#include <utility>
#include <vector>

using namespace tracker::modules;
using tracker::engine::create_module;
namespace tests = tracker::tests;

namespace {

using Settings = std::vector<std::pair<std::size_t, std::int32_t>>;
/// Frames that aren't silent, with their samples.
using Peaks = std::vector<std::pair<std::uint32_t, float>>;

/// Numbers of controllers.
namespace delay {
enum : std::size_t {
    dry,
    wet,
    left,
    right,
    volume_left,
    volume_right,
    mono,
    inverse,
    unit,
    multiplier,
    feedback,
    negative,
    all_pass
};
} // namespace delay
namespace echo {
enum : std::size_t { dry, wet, feedback, length, stereo, unit, offset, filter, frequency };
} // namespace echo

std::unique_ptr<Module> make(std::string_view type, const Settings& settings,
                             std::uint32_t rate = 44100) {
    auto module = create_module(type);
    REQUIRE(module);
    for (const auto& [number, value] : settings) {
        module->set_controller(number, value);
    }
    module->prepare(
        {.sample_rate = rate, .max_frames = 4096, .smoothing_frames = 0, .noise = nullptr});
    return module;
}

/// What becomes of a click with 1 in the left channel and 0.5 in the right one.
std::array<Peaks, 2> click(Module& module, std::uint32_t total, Timing timing = {}) {
    std::array<Peaks, 2> peaks;
    constexpr std::uint32_t block = 256;
    for (std::uint32_t done = 0; done < total; done += block) {
        std::array<std::array<float, block>, 2> input{};
        std::array<std::array<float, block>, 2> output{};
        if (done == 0) {
            input[0][0] = 1.0F;
            input[1][0] = 0.5F;
        }
        static_cast<void>(module.process({.frames = block,
                                          .timing = timing,
                                          .inputs = {input[0].data(), input[1].data()},
                                          .outputs = {output[0].data(), output[1].data()},
                                          .events = {}}));
        for (std::size_t c = 0; c < 2; ++c) {
            for (std::uint32_t i = 0; i < block; ++i) {
                if (std::fabs(output[c][i]) > 1.0e-7F) {
                    peaks[c].emplace_back(done + i, output[c][i]);
                }
            }
        }
    }
    return peaks;
}

std::uint32_t first_frame(std::string_view type, const Settings& settings, std::uint32_t rate,
                          Timing timing) {
    const auto peaks = click(*make(type, settings, rate), rate * 2, timing);
    return peaks[0].empty() ? 0 : peaks[0].front().first;
}

Event note_on(NoteId note, std::uint32_t offset, std::int32_t velocity = max_velocity) {
    return {.type = EventType::note_on,
            .offset = offset,
            .value = pitch_base - 60 * 256,
            .velocity = velocity,
            .note = note,
            .key = 60};
}
Event note_off(NoteId note, std::uint32_t offset) {
    return {.type = EventType::note_off, .offset = offset, .note = note};
}

/// Sends events through a Delay. Their offsets count from the start of the whole.
std::vector<Event> play(Module& module, const std::vector<Event>& events, std::uint32_t total,
                        std::uint32_t block = 256) {
    std::vector<Event> sent;
    const std::vector<float> silence(block);
    std::array<std::vector<float>, 2> output{std::vector<float>(block), std::vector<float>(block)};
    auto next = events.begin();
    for (std::uint32_t done = 0; done < total; done += block) {
        std::vector<Event> now;
        for (; next != events.end() && next->offset < done + block; ++next) {
            now.push_back(*next);
            now.back().offset -= done;
        }
        tests::EventRecorder recorder;
        static_cast<void>(module.process({.frames = block,
                                          .inputs = {silence.data(), silence.data()},
                                          .outputs = {output[0].data(), output[1].data()},
                                          .events = now,
                                          .event_output = &recorder}));
        for (auto& [port, event, controller, automation] : recorder.sent) {
            event.offset += done;
            sent.push_back(event);
        }
    }
    return sent;
}

/// Checks that every note begins once and ends once.
void check_notes_end(const std::vector<Event>& events) {
    std::vector<NoteId> sounding;
    for (const auto& event : events) {
        const auto found = std::ranges::find(sounding, event.note);
        if (event.type == EventType::note_on) {
            CHECK(found == sounding.end());
            sounding.push_back(event.note);
        } else if (event.type == EventType::note_off) {
            REQUIRE(found != sounding.end());
            sounding.erase(found);
        }
    }
    CHECK(sounding.empty());
}

} // namespace

TEST_CASE("the Delay knows SunVox's units") {
    // 133 BPM and 7 ticks per line at 44100 Hz.
    constexpr Timing timing{.tick_length = 212210, .ticks_per_line = 7};
    struct Row {
        std::int32_t unit;
        std::int32_t value;
        std::int32_t multiplier;
        std::uint32_t frames;
    };
    constexpr std::array rows{Row{0, 0, 1, 1},       Row{0, 3, 1, 8},     Row{0, 256, 1, 689},
                              Row{0, 1, 15, 30},     Row{0, 101, 2, 542}, Row{1, 7, 1, 308},
                              Row{1, 101, 3, 13362}, Row{2, 0, 1, 44100}, Row{2, 3, 3, 44100},
                              Row{2, 101, 3, 1308},  Row{2, 256, 1, 172}, Row{3, 5, 1, 4144},
                              Row{3, 7, 3, 17406},   Row{4, 3, 1, 17407}, Row{5, 5, 1, 14506},
                              Row{6, 5, 1, 9671},    Row{6, 7, 3, 40617}, Row{7, 101, 3, 303},
                              Row{8, 1, 15, 1},      Row{8, 101, 3, 276}, Row{9, 255, 15, 3825}};
    for (const auto& row : rows) {
        CAPTURE(row.unit);
        CAPTURE(row.value);
        CAPTURE(row.multiplier);
        CHECK(first_frame("Delay",
                          {{delay::dry, 0},
                           {delay::unit, row.unit},
                           {delay::left, row.value},
                           {delay::multiplier, row.multiplier}},
                          44100, timing) == row.frames);
    }
    CHECK(first_frame("Delay", {{delay::dry, 0}, {delay::unit, 8}, {delay::left, 100}}, 96000,
                      timing) == 200);
}

TEST_CASE("the longest Delay is a minute") {
    const auto module = make(
        "Delay", {{delay::dry, 0}, {delay::unit, 4}, {delay::left, 256}, {delay::multiplier, 15}},
        8000);
    const auto peaks = click(*module, 8000 * 61, {.tick_length = 256 * 1000, .ticks_per_line = 6});
    CHECK(peaks[0] == Peaks{{8000 * 60, 1.0F}});
}

TEST_CASE("the range of a time depends on its unit") {
    // Automation in the middle of its range.
    const auto automated = [](std::string_view type, std::size_t time, std::size_t unit,
                              std::int32_t kind) {
        const auto module = make(type, {{unit, kind}});
        const std::array event{Event{.type = EventType::controller,
                                     .controller = static_cast<std::uint16_t>(time),
                                     .value = 1,
                                     .automation = 0x4000}};
        static_cast<void>(module->process({.events = event}));
        return module->controller(time);
    };
    CHECK(automated("Delay", delay::left, delay::unit, 0) == 128);
    CHECK(automated("Delay", delay::right, delay::unit, 1) == 2000);
    CHECK(automated("Delay", delay::left, delay::unit, 2) == 4096);
    CHECK(automated("Delay", delay::left, delay::unit, 4) == 128);
    CHECK(automated("Delay", delay::left, delay::unit, 9) == 16384);
    CHECK(automated("Echo", echo::length, echo::unit, 1) == 2000);
    CHECK(automated("Echo", echo::length, echo::unit, 6) == 128);
    CHECK(automated("Vibrato", 2, 5, 0) == 1024);
    CHECK(automated("Vibrato", 2, 5, 2) == 8192);

    // Files can go beyond that.
    const auto first = [](std::string_view type, const Settings& settings) {
        return click(*make(type, settings), 140000)[0].front().first;
    };
    CHECK(first("Delay", {{delay::dry, 0}, {delay::unit, 1}, {delay::left, 3000}}) == 132300);
    CHECK(first("Delay", {{delay::dry, 0}, {delay::left, 3000}}) == 8074);
    CHECK(first("Echo", {{echo::dry, 0}, {echo::unit, 1}, {echo::length, 1000}}) == 44100);
    CHECK(first("Echo", {{echo::dry, 0}, {echo::length, 300}}) == 51679);
}

TEST_CASE("the editor shows the range that belongs to the unit") {
    namespace editor = tracker::editor;
    auto module = editor::make_module(*editor::find_module_type("Delay"));
    const auto set = [&](std::size_t index, std::int32_t value) {
        const auto type = editor::module_type_of(module);
        REQUIRE(type);
        editor::set_controller(module, *type, type->controllers[index], value);
    };
    const auto left = [&] { return editor::module_type_of(module)->list->infos[delay::left]; };
    CHECK(left().max == 256);
    set(delay::unit, 1);
    CHECK(left().max == 4000);
    CHECK(editor::pattern_value(left(), 2000) == 0x4000);
    set(delay::left, 3000);
    set(delay::unit, 0);
    // The value stays, as in SunVox.
    CHECK(left().max == 256);
    CHECK(editor::controller_value(module, left()) == 3000);

    // A MetaModule can't follow the unit inside, so it takes the one that it finds.
    const auto song =
        tests::make_song({tests::make_output({1}),
                          tests::make_effect("Delay", {0, 256, 3000, 9, 0, 0, 0, 0, 1}, {})});
    const auto outer = tests::make_metamodule(song, {}, {}, {{1, 3}});
    const auto type = editor::module_type_of(outer);
    REQUIRE(type);
    const auto& info = type->controllers[tracker::core::metamodule::fixed_controllers];
    CHECK(info.max == 4000);
    CHECK(info.initial == 3000);
    CHECK(info.unit_maxima.empty());
}

TEST_CASE("feedback and the all-pass filter of the Delay") {
    const auto left = [](Settings settings) {
        const Settings common{{delay::dry, 64},
                              {delay::unit, 9},
                              {delay::left, 5},
                              {delay::right, 7},
                              {delay::feedback, 16384}};
        settings.insert(settings.begin(), common.begin(), common.end());
        auto peaks = click(*make("Delay", settings), 256);
        peaks[0].resize(4);
        return peaks[0];
    };
    CHECK(left({}) == Peaks{{0, 0.25F}, {5, 1.0F}, {10, 0.5F}, {15, 0.25F}});
    CHECK(left({{delay::negative, 1}}) == Peaks{{0, 0.25F}, {5, 1.0F}, {10, -0.5F}, {15, 0.25F}});
    CHECK(left({{delay::inverse, 1}}) == Peaks{{0, 0.25F}, {5, -1.0F}, {10, 0.5F}, {15, -0.25F}});
    CHECK(left({{delay::all_pass, 1}}) ==
          Peaks{{0, -0.25F}, {5, 0.75F}, {10, 0.375F}, {15, 0.1875F}});
    CHECK(left({{delay::all_pass, 1}, {delay::negative, 1}}) ==
          Peaks{{0, 0.75F}, {5, 0.75F}, {10, -0.375F}, {15, 0.1875F}});
    CHECK(left({{delay::all_pass, 1}, {delay::inverse, 1}}) ==
          Peaks{{0, -0.25F}, {5, -0.75F}, {10, 0.375F}, {15, -0.1875F}});
    // The volume comes after the feedback.
    CHECK(left({{delay::wet, 128}, {delay::volume_left, 128}}) ==
          Peaks{{0, 0.25F}, {5, 0.25F}, {10, 0.125F}, {15, 0.0625F}});
}

TEST_CASE("the Echo knows SunVox's units and the offset of the right channel") {
    constexpr Timing timing{.tick_length = 212210, .ticks_per_line = 7};
    const auto echoes = [&](Settings settings) {
        const Settings common{{echo::dry, 0}, {echo::wet, 256}};
        settings.insert(settings.begin(), common.begin(), common.end());
        const auto peaks = click(*make("Echo", settings), 100000, timing);
        return std::pair(peaks[0].front().first, peaks[1].front().first);
    };
    using Pair = std::pair<std::uint32_t, std::uint32_t>;
    CHECK(echoes({{echo::length, 0}}) == Pair{1, 1});
    CHECK(echoes({{echo::length, 101}}) == Pair{17398, 8699});
    CHECK(echoes({{echo::unit, 1}, {echo::length, 255}}) == Pair{11245, 5622});
    CHECK(echoes({{echo::unit, 2}, {echo::length, 100}}) == Pair{441, 220});
    CHECK(echoes({{echo::unit, 3}, {echo::length, 5}}) == Pair{4144, 2072});
    CHECK(echoes({{echo::unit, 4}, {echo::length, 5}}) == Pair{29013, 14506});
    CHECK(echoes({{echo::unit, 5}, {echo::length, 5}}) == Pair{14506, 7253});
    CHECK(echoes({{echo::unit, 6}, {echo::length, 5}}) == Pair{9671, 4835});
    const auto offset = [&](std::int32_t value) {
        return echoes({{echo::unit, 1}, {echo::length, 10}, {echo::offset, value}}).second;
    };
    CHECK(offset(0) == 441);
    CHECK(offset(100) == 1);
    CHECK(offset(8192) == 110);
    CHECK(offset(32768) == 441);
    CHECK(echoes({{echo::unit, 1}, {echo::length, 10}, {echo::stereo, 0}}).second == 441);
    // Four seconds at most.
    const auto module = make("Echo", {{echo::dry, 0}, {echo::unit, 4}, {echo::length, 256}}, 8000);
    CHECK(click(*module, 40000)[0].front().first == 32000);
}

TEST_CASE("the Echo's filter acts on every echo") {
    const auto echoes = [](std::int32_t filter, std::int32_t frequency) {
        std::array<float, 3> found{};
        const auto module = make("Echo", {{echo::dry, 0},
                                          {echo::wet, 256},
                                          {echo::unit, 1},
                                          {echo::length, 10},
                                          {echo::filter, filter},
                                          {echo::frequency, frequency}});
        const auto peaks = click(*module, 1024);
        for (const auto& [frame, value] : peaks[0]) {
            if (frame == 441 || frame == 442 || frame == 882) {
                found[frame == 882 ? 2 : frame - 441] = value;
            }
        }
        return found;
    };
    const auto check = [](std::array<float, 3> found, std::array<float, 3> expected) {
        for (std::size_t i = 0; i < found.size(); ++i) {
            CHECK(std::fabs(found[i] - expected[i]) < 2.0e-6F);
        }
    };
    check(echoes(1, 2000), {0.247949F, 0.186471F, 0.030739F});
    check(echoes(2, 2000), {0.752051F, -0.186471F, 0.28279F});
    check(echoes(1, 22000), {0.956477F, 0.041629F, 0.457424F});
    check(echoes(1, 0), {0.0F, 0.0F, 0.0F});
    check(echoes(2, 0), {1.0F, 0.0F, 0.5F});
}

TEST_CASE("the Delay sends notes on, and repeats them more quietly") {
    // 3000 frames.
    const Settings common{{delay::unit, 9}, {delay::left, 200}, {delay::multiplier, 15}};
    const auto run = [&](const Settings& more, const std::vector<Event>& events,
                         std::uint32_t total = 40000) {
        auto settings = common;
        settings.insert(settings.end(), more.begin(), more.end());
        auto sent = play(*make("Delay", settings), events, total);
        CHECK(play(*make("Delay", settings), events, total, 77) == sent);
        return sent;
    };
    const std::vector<Event> note{note_on(1, 1024), note_off(1, 1536)};

    auto sent = run({}, note);
    REQUIRE(sent.size() == 2);
    CHECK(sent[0].offset == 4024);
    CHECK(sent[0].velocity == max_velocity);
    CHECK(sent[0].value == note[0].value);
    CHECK(sent[1].offset == 4536);
    check_notes_end(sent);

    sent = run({{delay::feedback, 29491}}, note);
    check_notes_end(run({{delay::feedback, 29491}}, note, 300000));
    constexpr std::array<std::int32_t, 10> velocities{256, 230, 206, 185, 166,
                                                      149, 134, 120, 107, 96};
    for (std::size_t i = 0; i < velocities.size(); ++i) {
        CHECK(sent[2 * i].offset == 4024 + 3000 * i);
        CHECK(sent[2 * i].velocity == velocities[i]);
        CHECK(sent[2 * i + 1].offset == 4536 + 3000 * i);
    }

    // Wet and the left volume count, but not in the feedback. Loud ones stop at the limit.
    sent = run({{delay::wet, 128}, {delay::volume_left, 128}, {delay::feedback, 16384}}, note);
    CHECK(sent[0].velocity == 64);
    CHECK(sent[2].velocity == 32);
    CHECK(run({{delay::wet, 512}}, {note_on(1, 0, 200), note_off(1, 9)})[0].velocity == 256);
    // A silent note is still a note.
    CHECK(run({{delay::wet, 0}}, note).size() == 2);

    // Each repetition of a long note is a note of its own.
    sent = run({{delay::feedback, 16384}}, {note_on(1, 0), note_off(1, 10000)}, 80000);
    check_notes_end(sent);
    CHECK(sent[1].type == EventType::note_on);
    CHECK(sent[1].note != sent[0].note);

    // The velocity and the pitch of a note can change.
    sent = run({}, {note_on(1, 0),
                    {.type = EventType::velocity, .offset = 100, .velocity = 64, .note = 1},
                    {.type = EventType::pitch, .offset = 200, .value = 5000, .note = 1},
                    note_off(1, 300)});
    REQUIRE(sent.size() == 4);
    CHECK(sent[1].velocity == 64);
    CHECK(sent[1].note == sent[0].note);
    CHECK(sent[2].value == 5000);
    CHECK(sent[2].offset == 3200);
}

TEST_CASE("the Delay loses no end of a note") {
    const Settings endless{{delay::unit, 9}, {delay::left, 200}, {delay::feedback, 32768}};
    SUBCASE("when everything ends") {
        for (const auto type : {EventType::all_notes_off, EventType::stop}) {
            const auto sent =
                play(*make("Delay", endless), {note_on(1, 0), {.type = type, .offset = 700}}, 4000);
            CHECK(sent.size() == 6); // At 200, 400 and 600, and as many ends.
            check_notes_end(sent);
            CHECK(sent.back().offset == 700);
        }
    }
    SUBCASE("when the delay changes") {
        for (const std::int32_t length : {10, 256}) {
            const auto sent = play(*make("Delay", {{delay::unit, 9}, {delay::left, 200}}),
                                   {note_on(1, 0),
                                    note_off(1, 50),
                                    {.type = EventType::controller,
                                     .controller = delay::left,
                                     .offset = 100,
                                     .value = length}},
                                   1000);
            REQUIRE(sent.size() == 2);
            CHECK(sent[0].offset == (length == 10 ? 100 : 256));
            CHECK(sent[1].offset == (length == 10 ? 100 : 306));
            check_notes_end(sent);
        }
    }
    SUBCASE("when there are too many") {
        std::vector<Event> events;
        for (std::uint32_t i = 0; i < 3000; ++i) {
            events.push_back(note_on(i + 1, i / 2));
        }
        for (std::uint32_t i = 0; i < 3000; ++i) {
            events.push_back(note_off(i + 1, 1500 + i / 2));
        }
        events.push_back({.type = EventType::all_notes_off, .offset = 20000});
        const auto sent = play(*make("Delay", endless), events, 21000);
        CHECK(sent.size() >= 512);
        check_notes_end(sent);
        // Without a limit for such short delays, notes would repeat at every frame.
        const auto fast = play(*make("Delay", {{delay::unit, 9},
                                               {delay::left, EventDelay::min_repeat_frames - 1},
                                               {delay::feedback, 32768}}),
                               {note_on(1, 0), note_off(1, 5)}, 4000);
        CHECK(fast.size() == 2);
    }
}

TEST_CASE("a Generator plays what a Delay sends it") {
    auto song = tests::make_song(
        {tests::make_output({2}),
         tests::make_effect("Delay", {256, 256, 200, 0, 256, 256, 0, 0, 9, 15}, {}),
         tests::make_generator({}, {1})});
    auto pattern = tests::make_pattern(1, 16);
    tests::cell(pattern, 0, 0) = tests::note(49, 1);
    tests::cell(pattern, 0, 1) = tests::note(tracker::core::NoteEvent::note_off, -1);
    tests::place(song, std::move(pattern), 0);
    tracker::engine::Engine engine(std::make_shared<const tracker::core::Project>(std::move(song)),
                                   {.sample_rate = 44100});
    engine.start();
    std::vector<float> left(12000);
    std::vector<float> right(12000);
    engine.render(left, right);
    const auto loud = [&](std::size_t from, std::size_t to) {
        return std::any_of(left.begin() + static_cast<std::ptrdiff_t>(from),
                           left.begin() + static_cast<std::ptrdiff_t>(to),
                           [](float sample) { return std::fabs(sample) > 0.01F; });
    };
    CHECK(!loud(0, 3000));
    CHECK(loud(3000, 3200));
    CHECK(!loud(11000, 12000));
}
