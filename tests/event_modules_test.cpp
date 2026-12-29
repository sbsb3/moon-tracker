// The modules that send events: what each of them sends, and how the engine passes it on.

#include "engine/engine.h"
#include "modules/registry.h"
#include "tests/event_recorder.h"
#include "tests/playback_songs.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <ostream> // doctest prints strings with it.
#include <set>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

using namespace tracker;
using namespace tracker::tests;
using namespace tracker::modules;
using engine::Engine;

namespace {

constexpr std::uint32_t rate = 48000;

Event play_note(NoteId id, std::int32_t key, std::uint32_t offset = 0,
                std::int32_t velocity = max_velocity) {
    return {.type = EventType::note_on,
            .offset = offset,
            .value = pitch_base - key * 256,
            .velocity = velocity,
            .note = id,
            .key = key,
            .lane = 0};
}
Event end_note(NoteId id, std::uint32_t offset = 0) {
    return {.type = EventType::note_off, .offset = offset, .note = id};
}

/// A module by itself. Controllers are found by their ID.
class Bench {
public:
    explicit Bench(std::string_view type, std::vector<std::uint32_t> ports = {0})
        : module(create_from_sunvox_type(type)), output(std::move(ports)) {
        REQUIRE(module);
        prepare();
    }

    void prepare() { module->prepare({.sample_rate = rate, .noise = nullptr, .seed = 1}); }

    std::size_t index(std::string_view id) const {
        const auto infos = module->controllers();
        const auto info = std::ranges::find(infos, id, &ControllerInfo::id);
        REQUIRE(info != infos.end());
        return static_cast<std::size_t>(info - infos.begin());
    }
    /// In the units that people see.
    void set(std::string_view id, std::int32_t value) {
        const auto i = index(id);
        module->set_controller(i, value + module->controllers()[i].zero);
    }
    Event change(std::string_view id, std::int32_t value, std::uint32_t offset = 0) const {
        const auto i = index(id);
        return {.type = EventType::controller,
                .controller = static_cast<std::uint16_t>(i),
                .offset = offset,
                .value = value + module->controllers()[i].zero};
    }

    /// Returns what the module sends. The input is constant.
    std::vector<SentEvent> run(std::vector<Event> events, std::uint32_t frames = 64,
                               float input = 0.0F) {
        const std::vector<float> in(frames, input);
        std::vector<float> out(frames);
        output.sent.clear();
        CHECK(module->process({.frames = frames,
                               .inputs = {in.data(), in.data()},
                               .outputs = {out.data(), out.data()},
                               .events = events,
                               .event_output = &output}) == 0);
        return output.sent;
    }

    std::unique_ptr<Module> module;
    EventRecorder output;
};

/// The whole note of an event, counted from 0.
double note_of(const SentEvent& sent) { return (pitch_base - sent.event.value) / 256.0; }

std::shared_ptr<const core::Project> shared(core::Project song) {
    return std::make_shared<const core::Project>(std::move(song));
}

struct Sound {
    std::vector<float> left;
    std::vector<float> right;
};

Sound render(Engine& engine, std::size_t frames) {
    Sound sound{std::vector<float>(frames), std::vector<float>(frames)};
    engine.render(sound.left, sound.right);
    return sound;
}

float largest(std::span<const float> samples) {
    float result = 0.0F;
    for (const float sample : samples) {
        result = std::max(result, std::fabs(sample));
    }
    return result;
}

core::Module make_misc(const char* type, std::vector<std::int32_t> controllers = {},
                       std::vector<std::int32_t> inputs = {}) {
    return make_module(type, 0x08, std::move(controllers), std::move(inputs));
}

/// Notes on one track of module 1, which come every 8 lines and are cut after 4.
core::Project with_notes(std::vector<core::Module> modules) {
    auto song = make_song(std::move(modules));
    auto pattern = make_pattern(1, 32);
    for (std::uint32_t line = 0; line < 32; line += 8) {
        cell(pattern, 0, line) = note(60 + static_cast<int>(line), 1);
        cell(pattern, 0, line + 4) = note(128, -1);
    }
    place(song, std::move(pattern), 0);
    return song;
}

std::vector<core::ModuleData> multictl_target(int min, int max, int controller) {
    std::vector<std::byte> bytes;
    for (const int value : {min, max, controller, 0, 0, 0, 0, 0}) {
        for (int shift = 0; shift < 32; shift += 8) {
            bytes.push_back(static_cast<std::byte>(value >> shift & 0xFF));
        }
    }
    return {{0, bytes, std::nullopt, std::nullopt}};
}

} // namespace

TEST_CASE("the MultiSynth passes notes on and changes them") {
    Bench bench("MultiSynth", {0, 3});
    auto sent = bench.run({play_note(7, 60, 5), end_note(7, 9)});
    REQUIRE(sent.size() == 2);
    CHECK(sent[0].port == EventOutput::all_ports);
    CHECK(sent[0].event.type == EventType::note_on);
    CHECK(sent[0].event.offset == 5);
    CHECK(note_of(sent[0]) == 60);
    CHECK(sent[0].event.key == 60);
    CHECK(sent[0].event.velocity == max_velocity);
    CHECK(sent[1].event.type == EventType::note_off);
    CHECK(sent[1].event.note == sent[0].event.note);

    bench.set("transpose", -12);
    bench.set("finetune", 64);
    bench.set("velocity", 128);
    bench.set("phase", 1000);
    sent = bench.run({play_note(8, 60, 0, 128),
                      {.type = EventType::pitch, .value = pitch_base - 62 * 256, .note = 8},
                      {.type = EventType::velocity, .velocity = 64, .note = 8},
                      {.type = EventType::pitch, .value = 0, .note = 99}}); // Unknown.
    REQUIRE(sent.size() == 4);
    CHECK(note_of(sent[0]) == 48.25);
    CHECK(sent[0].event.velocity == 64);
    CHECK(sent[1].event.type == EventType::relative_offset);
    CHECK(sent[1].event.value == 1000);
    CHECK(note_of(sent[2]) == 50.25);
    CHECK(sent[3].event.velocity == 32);
}

TEST_CASE("the MultiSynth's options") {
    const auto notes = [](std::string_view option, std::vector<Event> events) {
        Bench bench("MultiSynth");
        bench.set(option, 1);
        return bench.run(std::move(events));
    };
    auto sent = notes(
        "static_note",
        {play_note(1, 70), {.type = EventType::pitch, .value = pitch_base - 72 * 256, .note = 1}});
    REQUIRE(sent.size() == 2);
    CHECK(note_of(sent[0]) == 60);
    CHECK(note_of(sent[1]) == 62);
    CHECK(notes("ignore_silent", {play_note(1, 70, 0, 0)}).empty());

    sent = notes("trigger", {play_note(1, 70), end_note(1), play_note(2, 71), play_note(3, 70)});
    REQUIRE(sent.size() == 4);
    CHECK(sent[1].event.type == EventType::note_on);
    CHECK(sent[2].event.type == EventType::note_off);
    CHECK(sent[2].event.note == sent[0].event.note);

    auto between = play_note(1, 44);
    between.value -= 205; // 44.8
    CHECK(note_of(notes("round_note", {between}).at(0)) == 45);
    CHECK(note_of(notes("round_pitch", {between}).at(0)) == 45);
    CHECK(note_of(notes("missed_note_offs", {between}).at(0)) ==
          doctest::Approx(44.8).epsilon(0.001));
    CHECK(note_of(notes("note_difference", {play_note(1, 70)}).at(0)) == 60);

    // C major, from any octave. Notes outside of it go to the nearest one in it.
    Bench bench("MultiSynth");
    std::vector<Event> scale{bench.change("record_scale", 1)};
    for (const int key : {60, 62, 64, 65, 67, 69, 71}) {
        scale.push_back(play_note(1, key));
    }
    scale.push_back(bench.change("record_scale", 0));
    CHECK(bench.run(scale).empty());
    CHECK(note_of(bench.run({play_note(1, 61)}).at(0)) == 60);
    CHECK(note_of(bench.run({play_note(2, 40)}).at(0)) == 40);
    CHECK(note_of(bench.run({play_note(3, 90)}).at(0)) == 89);
}

TEST_CASE("the MultiSynth chooses an output") {
    const std::vector<std::uint32_t> ports{1, 4, 6};
    const auto chosen = [&](std::int32_t mode, const std::vector<Event>& events) {
        Bench bench("MultiSynth", ports);
        bench.set("output_mode", mode);
        std::vector<std::uint32_t> result;
        for (const auto& sent : bench.run(events)) {
            if (sent.event.type == EventType::note_on) {
                result.push_back(sent.port);
            }
        }
        return result;
    };
    const std::vector<Event> four{play_note(1, 60), play_note(2, 61), play_note(3, 62),
                                  play_note(4, 63)};
    using Ports = std::vector<std::uint32_t>;
    CHECK(chosen(1, four) == Ports{1, 4, 6, 1});
    auto tracks = four;
    for (std::size_t i = 0; i < tracks.size(); ++i) {
        tracks[i].lane = std::uint64_t{5} << 32U | (3 - i);
    }
    CHECK(chosen(2, tracks) == Ports{1, 6, 4, 1});
    CHECK(chosen(3, four) == Ports{1, 4, 6, 1});
    // The second output is the only one without a note.
    CHECK(chosen(3, {play_note(1, 60), play_note(2, 61), play_note(3, 62), end_note(2),
                     play_note(4, 63)}) == Ports{1, 4, 6, 4});

    std::vector<Event> many;
    for (NoteId id = 1; id <= 100; ++id) {
        many.push_back(play_note(id, 60));
    }
    for (const std::int32_t mode : {4, 5, 6}) {
        const auto result = chosen(mode, many);
        CHECK(std::set(result.begin(), result.end()) == std::set(ports.begin(), ports.end()));
        const bool repeats = std::ranges::adjacent_find(result) != result.end();
        CHECK(repeats == (mode != 6));
    }

    // A note ends where it began, whatever happened in between.
    Bench bench("MultiSynth", ports);
    bench.set("output_mode", 1);
    const auto sent = bench.run({play_note(1, 61), bench.change("output_mode", 0), end_note(1)});
    CHECK(sent.at(1).port == 4);
}

TEST_CASE("the MultiSynth uses its curves") {
    Bench bench("MultiSynth");
    std::vector<std::byte> by_key(128, std::byte{255});
    by_key[60] = std::byte{0};
    std::vector<std::byte> by_velocity(257, std::byte{255});
    by_velocity[0] = std::byte{0};
    std::vector<std::byte> pitches;
    for (int i = 0; i < 128; ++i) {
        pitches.push_back(std::byte{0});
        pitches.push_back(static_cast<std::byte>(0x40 + (127 - i))); // Upside down.
    }
    std::vector<std::string> issues;
    bench.module->load_data(std::vector<DataBlock>{{0, by_key}, {2, by_velocity}, {3, pitches}},
                            issues);
    CHECK(issues.empty());
    const auto sent = bench.run({play_note(1, 60), play_note(2, 61, 0, 10)});
    CHECK(sent.at(0).event.velocity == 0);
    CHECK(sent.at(1).event.velocity == max_velocity);
    CHECK(note_of(sent.at(1)) == 66);
    bench.module->load_data(std::vector<DataBlock>{{3, by_key}}, issues);
    CHECK(issues == std::vector<std::string>{"a curve is damaged"});
}

TEST_CASE("more notes than the MultiSynth remembers don't hang") {
    Bench bench("MultiSynth");
    std::vector<Event> events;
    for (NoteId id = 1; id <= 500; ++id) {
        events.push_back(play_note(id, static_cast<std::int32_t>(id % 100)));
    }
    events.push_back({.type = EventType::all_notes_off});
    std::set<NoteId> held;
    for (const auto& sent : bench.run(events)) {
        if (sent.event.type == EventType::note_on) {
            held.insert(sent.event.note);
        } else {
            held.erase(sent.event.note);
        }
    }
    CHECK(held.empty());
}

TEST_CASE("the Glide slides from note to note") {
    Bench bench("Glide");
    auto sent = bench.run({play_note(1, 60)}, 4800);
    REQUIRE(sent.size() == 1); // Nothing to slide from.
    CHECK(note_of(sent[0]) == 60);
    sent = bench.run({end_note(1), play_note(2, 72)}, 9600);
    REQUIRE(sent.size() > 5);
    CHECK(sent[0].event.type == EventType::note_off);
    CHECK(note_of(sent[1]) == 60);
    CHECK(sent[1].event.type == EventType::note_on);
    for (std::size_t i = 2; i < sent.size(); ++i) {
        CHECK(sent[i].event.type == EventType::pitch);
        CHECK(note_of(sent[i]) > note_of(sent[i - 1]));
    }
    CHECK(note_of(sent.back()) == 72);
    CHECK(sent[2].event.offset - sent[1].event.offset <= rate / 150);

    // A note on another track slides from the last one too, but leaves it alone.
    auto other = play_note(3, 48);
    other.lane = 1;
    sent = bench.run({other}, 9600);
    CHECK(note_of(sent.at(0)) == 72);
    CHECK(note_of(sent.back()) == 48);
    CHECK(std::ranges::all_of(sent, [](const auto& one) { return one.event.note == 3; }));

    // After a pause, if asked, a note starts where it belongs.
    bench.set("reset_on_first", 1);
    CHECK(note_of(bench.run({{.type = EventType::all_notes_off}, play_note(5, 30)}).back()) == 30);

    bench.prepare();
    bench.set("response", 1000);
    bench.set("octave", 1);
    bench.set("pitch", -10); // In tenths.
    bench.set("divide", 2);
    sent = bench.run({play_note(1, 60), play_note(2, 62)}, 4800);
    CHECK(sent.size() == 3);
    CHECK(note_of(sent.back()) == 61);
    sent = bench.run({bench.change("reset", 1)});
    CHECK(sent.size() == 1);
    CHECK(sent.at(0).event.type == EventType::note_off);
}

TEST_CASE("the Glide without polyphony plays one note for all that are held") {
    Bench bench("Glide");
    bench.set("polyphony", 0);
    const auto track = [](Event event, std::uint64_t lane) {
        event.lane = lane;
        return event;
    };
    CHECK(bench.run({play_note(1, 48)}).size() == 1);
    // Only the pitch moves, not the velocity, and there is no new note.
    auto sent = bench.run({track(play_note(2, 60, 0, 100), 1)}, 9600);
    REQUIRE(sent.size() > 5);
    for (const auto& one : sent) {
        CHECK(one.event.type == EventType::pitch);
        CHECK(one.event.note == 1);
    }
    CHECK(note_of(sent.back()) == 60);
    // The end of an older note does nothing, and that of the latest goes back to the one before.
    sent = bench.run({track(play_note(3, 72), 2), end_note(2)}, 9600);
    CHECK(note_of(sent.back()) == 72);
    sent = bench.run({end_note(3)}, 9600);
    CHECK(note_of(sent.back()) == 48);
    sent = bench.run({end_note(1)}, 9600);
    REQUIRE(sent.size() == 1);
    CHECK(sent[0].event.type == EventType::note_off);
    CHECK(sent[0].event.note == 1);

    // Another kind of polyphony ends what sounds.
    CHECK(bench.run({play_note(4, 48)}, 9600).size() == 1);
    CHECK(bench.run({bench.change("polyphony", 0)}, 9600).empty());
    sent = bench.run({bench.change("polyphony", 1)}, 9600);
    REQUIRE(sent.size() == 1);
    CHECK(sent[0].event.type == EventType::note_off);
}

TEST_CASE("the Glide moves notes like SunVox's") {
    // How far, in 1/128 semitones, with the pitch, its scale, and the factor and divisor.
    const auto moved = [](std::int32_t pitch, std::int32_t scale, std::int32_t multiply,
                          std::int32_t divide) {
        Bench bench("Glide");
        bench.set("response", 1000);
        bench.set("pitch", pitch);
        bench.set("pitch_scale", scale);
        bench.set("multiply", multiply);
        bench.set("divide", divide);
        const auto low = note_of(bench.run({play_note(1, 36)}).at(0)) - 36;
        const auto high = note_of(bench.run({end_note(1), play_note(2, 72)}).at(1)) - 72;
        CHECK(low == high); // The scale concerns the pitch setting only.
        return high * 128;
    };
    CHECK(moved(0, 50, 1, 1) == 0);
    CHECK(moved(-108, 2, 1, 1) == doctest::Approx(-28).epsilon(0.02));
    CHECK(moved(100, 200, 1, 1) == doctest::Approx(2560));
    CHECK(moved(-33, 33, 1, 1) == doctest::Approx(-139).epsilon(0.01));
    CHECK(moved(0, 100, 3, 1) == doctest::Approx(2435).epsilon(0.001));
}

TEST_CASE("the event modules take some automation as it is") {
    // As in SunVox: most controllers are scaled to their range, but these aren't.
    const auto takes = [](std::string_view type, std::string_view id) {
        Bench bench(type);
        return bench.module->controllers()[bench.index(id)].scaling == Scaling::numeric;
    };
    for (const auto* id : {"octave", "multiply", "divide"}) {
        CHECK(takes("Glide", id));
    }
    for (const auto* id : {"first_note", "range", "transpose"}) {
        CHECK(takes("Ctl2Note", id));
    }
    for (const auto* id : {"first_note", "range", "out_controller"}) {
        CHECK(takes("Pitch2Ctl", id));
    }
    CHECK(takes("Velocity2Ctl", "out_controller"));
    CHECK(takes("Sound2Ctl", "out_controller"));
    CHECK_FALSE(takes("Glide", "pitch"));
    CHECK_FALSE(takes("Ctl2Note", "finetune"));
}

TEST_CASE("the MultiCtl scales, bends and quantizes its value") {
    const auto send = [](Bench& bench, std::int32_t value) {
        const auto sent = bench.run({bench.change("value", value)});
        REQUIRE(sent.size() == 1);
        CHECK(sent[0].controller == 5);
        CHECK(sent[0].port == 0);
        return sent[0].automation;
    };
    Bench bench("MultiCtl");
    CHECK(bench.run({bench.change("value", 100)}).empty()); // It has no target.
    std::vector<std::string> issues;
    const auto load = [&](int min, int max) {
        const auto data = multictl_target(min, max, 5);
        bench.module->load_data(std::vector<DataBlock>{{0, data[0].bytes}}, issues);
    };
    load(0, 0x8000);
    CHECK(send(bench, 1234) == 1234);
    CHECK(send(bench, 1234) == 1234); // Again: the target may have changed meanwhile.
    bench.set("gain", 512);
    CHECK(send(bench, 1000) == 2000);
    CHECK(send(bench, 30000) == 32768);
    bench.set("gain", 256);
    bench.set("out_offset", -100);
    CHECK(send(bench, 1000) == 900);
    CHECK(send(bench, 50) == 0);
    bench.set("out_offset", 0);
    bench.set("quantization", 3);
    CHECK(send(bench, 16383) == 0);
    CHECK(send(bench, 32767) == 16384);
    CHECK(send(bench, 32768) == 32768);
    bench.set("quantization", 0);
    CHECK(send(bench, 32767) == 0);
    bench.set("quantization", 32768);
    load(200, 100); // Upside down.
    CHECK(send(bench, 0) == 200);
    CHECK(send(bench, 32768) == 100);

    std::vector<std::byte> curve(257 * 2);
    curve[2 * 2 + 1] = std::byte{1}; // 256 at the third point, and 0 elsewhere.
    load(0, 0x8000);
    bench.module->load_data(std::vector<DataBlock>{{1, curve}}, issues);
    CHECK(send(bench, 256) == 256);
    CHECK(send(bench, 192) == 128);
    CHECK(send(bench, 512) == 0);
    CHECK(issues.empty());
    bench.module->load_data(std::vector<DataBlock>{{1, std::span(curve).first(9)}}, issues);
    CHECK(issues.size() == 1);
}

TEST_CASE("the MultiCtl moves gradually if asked") {
    Bench bench("MultiCtl");
    std::vector<std::string> issues;
    const auto data = multictl_target(0, 0x8000, 1);
    bench.module->load_data(std::vector<DataBlock>{{0, data[0].bytes}}, issues);
    bench.set("response", 300);
    CHECK(bench.run({}, 4800).empty());
    const auto sent = bench.run({bench.change("value", 20000)}, 48000);
    REQUIRE(sent.size() > 5);
    // Each step covers 0.3 squared of the way, as in SunVox.
    CHECK(sent[0].automation == 1800);
    CHECK(sent[1].automation == 3438);
    CHECK(std::ranges::is_sorted(sent, {}, &SentEvent::automation));
    CHECK(sent.back().automation == 20000);
    CHECK(bench.run({}, 4800).empty());
}

TEST_CASE("the Sound2Ctl follows the level of its input") {
    Bench bench("Sound2Ctl");
    bench.set("out_controller", 9);
    auto sent = bench.run({}, rate, -0.5F);
    REQUIRE_FALSE(sent.empty());
    CHECK(sent.size() <= 50);
    CHECK(sent[0].event.offset == rate / 50);
    CHECK(sent[0].controller == 9);
    CHECK(sent[0].automation < 10000); // It is smoothed.
    CHECK(sent.back().automation == 16384);
    CHECK(sent[0].automation == 8192); // Half of the way.
    CHECK(sent[1].automation == 12288);
    CHECK(bench.run({}, rate, 0.5F).empty()); // The same level.
    bench.set("only_changes", 0);
    CHECK(bench.run({}, rate, 0.5F).size() == 50);

    bench.set("smooth", 0);
    bench.set("absolute", 0);
    CHECK(bench.run({}, rate, -0.5F).back().automation == 8192);
    CHECK(bench.run({}, rate, 0.0F).back().automation == 16384);
    bench.set("out_min", 1000);
    bench.set("out_max", 0);
    CHECK(bench.run({}, rate, 1.0F).back().automation == 0);
    bench.set("mode", 0);
    CHECK(bench.run({}, rate, -1.0F).back().automation == 1000);
}

TEST_CASE("the Pitch2Ctl and the Velocity2Ctl turn notes into values") {
    Bench pitch("Pitch2Ctl");
    pitch.set("out_controller", 3);
    // A5 is note 69 from 0. The archive tunes it to 880 Hz.
    auto sent = pitch.run({play_note(1, 69), end_note(1)});
    REQUIRE(sent.size() == 1);
    CHECK(sent[0].controller == 3);
    CHECK(std::abs(sent[0].automation - 880) <= 1);
    pitch.set("mode", 1);
    pitch.set("first_note", 48);
    pitch.set("range", 24);
    pitch.set("note_off", 1);
    sent = pitch.run({play_note(1, 60), play_note(2, 72), end_note(1), end_note(2)});
    REQUIRE(sent.size() == 3); // The first note isn't the latest, so its end does nothing.
    CHECK(sent[0].automation == 16384);
    CHECK(sent[1].automation == 32768);
    CHECK(sent[2].automation == 0);
    // The end of the latest goes back to the one that is still held.
    sent = pitch.run({play_note(1, 60), play_note(2, 72), end_note(2), end_note(1)});
    REQUIRE(sent.size() == 4);
    CHECK(sent[2].automation == 16384);
    CHECK(sent[3].automation == 0);
    CHECK(pitch.run({play_note(1, 20)}).at(0).automation == 0);
    pitch.set("range", 0);
    CHECK(pitch.run({play_note(1, 48)}).at(0).automation == 32768);

    Bench velocity("Velocity2Ctl");
    velocity.set("out_controller", 200);
    velocity.set("out_offset", 100);
    velocity.set("note_off", 2);
    sent = velocity.run(
        {play_note(1, 60, 0, 128), {.type = EventType::velocity, .note = 1}, end_note(1)});
    REQUIRE(sent.size() == 3);
    CHECK(sent[0].controller == 200);
    CHECK(sent[0].automation == 16484);
    CHECK(sent[1].automation == 100);
    CHECK(sent[2].automation == 32768);
    // The offset doesn't lead beyond OUT min and OUT max.
    velocity.set("out_min", 30000);
    velocity.set("out_max", 3000);
    velocity.set("out_offset", 3616);
    sent = velocity.run({play_note(1, 60, 0, 0), play_note(2, 60, 0, 256), end_note(2)});
    REQUIRE(sent.size() == 3);
    CHECK(sent[0].automation == 30000);
    CHECK(sent[1].automation == 6616);
    CHECK(sent[2].automation == 30000); // The velocity of the first note.
}

TEST_CASE("the Ctl2Note plays its pitch") {
    Bench bench("Ctl2Note");
    bench.set("first_note", 48);
    bench.set("range", 12);
    bench.set("transpose", 12);
    auto sent = bench.run({bench.change("pitch", 16384), bench.change("pitch", 16400),
                           bench.change("pitch", 32768), bench.change("pitch", 0)});
    REQUIRE(sent.size() == 4); // One note that slides, also within a semitone.
    CHECK(sent[0].event.type == EventType::note_on);
    CHECK(note_of(sent[0]) == 66);
    CHECK(sent[1].event.type == EventType::pitch);
    CHECK(note_of(sent[1]) == 66 + 1 / 256.0);
    CHECK(sent[2].event.type == EventType::pitch);
    CHECK(note_of(sent[2]) == 72);
    CHECK(sent[3].event.type == EventType::note_off);
    CHECK(sent[3].event.note == sent[0].event.note);

    bench.set("note_on", 0);
    CHECK(bench.run({bench.change("pitch", 16384)}).empty());
    sent = bench.run({bench.change("state", 1), bench.change("pitch", 32768),
                      bench.change("velocity", 20), bench.change("state", 0)});
    REQUIRE(sent.size() == 3); // The note keeps its pitch.
    CHECK(note_of(sent[0]) == 66);
    CHECK(sent[1].event.velocity == 20);
    CHECK(sent[2].event.type == EventType::note_off);
}

TEST_CASE("a module played by a MultiSynth sounds as if it was played directly") {
    auto tuned = make_generator({128, 0, 128, 0, 0, 8, 0, 1});
    tuned.finetune = 77;
    tuned.relative_note = -5;
    auto direct = with_notes({make_output({1}), tuned});
    auto played = tuned;
    played.inputs = {1};
    const auto through = with_notes({make_output({2}), make_misc("MultiSynth"), played});
    const auto listen = [](const core::Project& song) {
        Engine engine(shared(song), {});
        CHECK(engine.issues().empty());
        engine.start();
        return render(engine, 200000);
    };
    const auto expected = listen(direct);
    const auto sound = listen(through);
    CHECK(largest(expected.left) > 0.1F);
    CHECK((sound.left == expected.left));
    CHECK((sound.right == expected.right));

    // Two of them on the way double it, and both notes end.
    const auto twice =
        with_notes({make_output({4}), make_misc("MultiSynth"), make_misc("MultiSynth", {}, {1}),
                    make_misc("MultiSynth", {}, {1}), [&] {
                        auto module = tuned;
                        module.inputs = {2, 3};
                        return module;
                    }()});
    const auto doubled = listen(twice);
    bool same = true;
    for (std::size_t i = 0; i < doubled.left.size(); ++i) {
        same = same && doubled.left[i] == 2.0F * expected.left[i];
    }
    CHECK(same);
}

TEST_CASE("a frequency becomes the value of a controller, whatever its range is") {
    // What SunVox 2.1.4d set when a Pitch2Ctl got the note C4, with 261 Hz: with its own settings,
    // with 256 as OUT min, and with 16384 as OUT max.
    struct Case {
        std::int32_t min = 0;
        std::int32_t max = 0;
        std::array<std::int32_t, 3> expected{};
    };
    for (const auto& [min, max, expected] :
         {Case{1, 1000, {261, 266, 130}}, Case{8, 1000, {261, 266, 134}},
          Case{1, 256, {256, 256, 128}}, Case{1, 2048, {261, 274, 130}},
          Case{1, 32768, {261, 514, 130}}}) {
        CAPTURE(max);
        const ControllerInfo info{
            .id = {}, .name = {}, .unit = {}, .min = min, .max = max, .scaling = Scaling::level};
        const auto level = to_automation(info, 261);
        CHECK(info.from_automation(level) == expected[0]);
        CHECK(info.from_automation(between(256, 32768, level)) == expected[1]);
        CHECK(info.from_automation(between(0, 16384, level)) == expected[2]);
    }
    const ControllerInfo filter{
        .id = {}, .name = {}, .unit = {}, .max = 14000, .scaling = Scaling::level};
    CHECK(filter.from_automation(to_automation(filter, 783)) == 783);
    CHECK(filter.from_automation(between(256, 32768, to_automation(filter, 783))) == 886);
    // The BPM of a MetaModule take automation as it is.
    const ControllerInfo tempo{
        .id = {}, .name = {}, .unit = {}, .min = 1, .max = 1000, .scaling = Scaling::numeric};
    CHECK(tempo.from_automation(to_automation(tempo, 261)) == 261);
    CHECK(tempo.from_automation(between(0, 16384, to_automation(tempo, 130))) == 65);
}

TEST_CASE("controllers can be moved by modules") {
    // Module 1 gets the notes. The generator's volume is its first controller.
    const auto level = [](core::Module source, bool constant = false) {
        source.inputs = constant ? std::vector<std::int32_t>{3} : std::vector<std::int32_t>{};
        auto generator = make_generator({0, 1, 128, 0, 0, 8, 0, 1}, {1});
        auto song = with_notes({make_output({2}), std::move(source), std::move(generator),
                                make_generator({256, 1, 128, 0, 0, 8, 0, 1})});
        auto pattern = make_pattern(2, 1);
        cell(pattern, 0, 0) = note(60, 2);
        cell(pattern, 1, 0) = note(60, 3);
        place(song, std::move(pattern), 0);
        Engine engine(shared(std::move(song)), {});
        engine.start();
        return largest(render(engine, 20000).left);
    };
    CHECK(level(make_misc("Pitch2Ctl", {1, 0, 0, 1, 0, 32768, 1})) > 0.3F);
    // As a frequency, 247 Hz are nearly the full volume of 256.
    CHECK(level(make_misc("Pitch2Ctl", {0, 0, 0, 1, 0, 32768, 1})) > 0.3F);
    CHECK(level(make_misc("Pitch2Ctl", {1, 0, 0, 1, 0, 32768, 0})) == 0.0F);  // No controller.
    CHECK(level(make_misc("Pitch2Ctl", {1, 0, 0, 1, 0, 32768, 99})) == 0.0F); // Unknown.
    CHECK(level(make_misc("Velocity2Ctl", {0, 0, 32768, 16384, 1})) > 0.3F);
    const std::vector<std::int32_t> sound2ctl{1000, 0, 1, 1024, 0, 1, 0, 32768, 1};
    CHECK(level(make_misc("Sound2Ctl", sound2ctl), true) > 0.3F);
    CHECK(level(make_misc("Sound2Ctl", sound2ctl), false) == 0.0F);
    auto muted = make_misc("Velocity2Ctl", {0, 0, 32768, 16384, 1});
    muted.flags |= core::Module::flag_mute;
    CHECK(level(muted) == 0.0F);
    muted.flags ^= core::Module::flag_mute | core::Module::flag_bypass;
    CHECK(level(muted) == 0.0F);
}

TEST_CASE("a MultiCtl has a target for each of its links") {
    auto multictl = make_misc("MultiCtl");
    multictl.data = multictl_target(0, 0x8000, 0);
    const auto second = multictl_target(0, 0x8000, 1);
    multictl.data[0].bytes.insert(multictl.data[0].bytes.end(), second[0].bytes.begin(),
                                  second[0].bytes.end());
    auto left = make_generator({0, 1, 0, 0, 0, 8, 0, 1}, {1});
    auto right = make_generator({0, 1, 256, 0, 0, 8, 0, 1}, {1});
    const auto listen = [&](std::int32_t left_port, std::int32_t right_port) {
        left.input_ports = {left_port};
        right.input_ports = {right_port};
        auto song = make_song({make_output({2, 3}), multictl, left, right});
        auto pattern = make_pattern(3, 4);
        cell(pattern, 0, 0) = note(60, 2);
        cell(pattern, 1, 0) = note(60, 3);
        cell(pattern, 2, 1) = control(1, 0x8000, 1);
        place(song, std::move(pattern), 0);
        Engine engine(shared(std::move(song)), {});
        engine.start();
        const auto sound = render(engine, 15000);
        return std::pair(largest(sound.left) > 0.1F, largest(sound.right) > 0.1F);
    };
    CHECK(listen(0, 1) == std::pair(false, true));
    CHECK(listen(1, 0) == std::pair(true, false));
}

TEST_CASE("a link can lead to a controller") {
    // Module 1 gets notes and sound. Its link leads to the volume of the generator, or elsewhere.
    const auto level = [](core::Module source, std::int32_t target) {
        source.inputs = {3};
        auto generator = make_generator({0, 1, 128, 0, 0, 8, 0, 1}, {1});
        generator.input_targets = {target};
        auto song = with_notes({make_output({2}), std::move(source), std::move(generator),
                                make_generator({256, 1, 128, 0, 0, 8, 0, 1})});
        auto pattern = make_pattern(2, 1);
        cell(pattern, 0, 0) = note(60, 2);
        cell(pattern, 1, 0) = note(60, 3);
        place(song, std::move(pattern), 0);
        Engine engine(shared(std::move(song)), {});
        engine.start();
        return largest(render(engine, 20000).left);
    };
    for (const int own : {0, 3}) { // The number that the module itself has doesn't matter.
        CHECK(level(make_misc("Pitch2Ctl", {1, 0, 0, 1, 0, 32768, own}), 1) > 0.3F);
        CHECK(level(make_misc("Pitch2Ctl", {0, 0, 0, 1, 0, 32768, own}), 1) > 0.3F);
        CHECK(level(make_misc("Velocity2Ctl", {0, 0, 32768, 16384, own}), 1) > 0.3F);
        CHECK(level(make_misc("Sound2Ctl", {1000, 0, 1, 1024, 0, 1, 0, 32768, own}), 1) > 0.3F);
    }
    const auto velocity = make_misc("Velocity2Ctl", {0, 0, 32768, 16384, 1});
    CHECK(level(velocity, 99) == 0.0F);
    CHECK(level(velocity, 1000) == 0.0F);
    CHECK(level(velocity, -1) == 0.0F);
}

TEST_CASE("neither notes nor sound go to a controller") {
    const auto level = [](const char* type, std::int32_t target) {
        const bool notes = std::string_view(type) == "MultiSynth";
        auto song = make_song({make_output({2}), make_misc(type), make_effect("Amplifier", {}, {1}),
                               make_generator({128, 1, 128, 0, 0, 8, 0, 1})});
        if (notes) {
            song.modules[2] = make_generator({128, 1, 128, 0, 0, 8, 0, 1}, {1});
        } else {
            song.modules[1]->inputs = {3};
        }
        song.modules[2]->input_targets = {target};
        auto pattern = make_pattern(1, 1);
        cell(pattern, 0, 0) = note(60, notes ? 1 : 3);
        place(song, std::move(pattern), 0);
        Engine engine(shared(std::move(song)), {});
        engine.start();
        return largest(render(engine, 5000).left);
    };
    for (const auto* const type : {"MultiSynth", "Amplifier"}) {
        CHECK(level(type, 0) > 0.1F);
        CHECK(level(type, 1) == 0.0F);
    }
}

TEST_CASE("a MultiCtl moves the controllers that its links lead to") {
    for (const bool stored : {false, true}) {
        auto multictl = make_misc("MultiCtl");
        if (stored) { // The other links have no settings.
            multictl.data = multictl_target(0, 0x8000, 0);
        }
        auto left = make_generator({0, 1, 0, 0, 0, 8, 0, 1}, {1});
        auto right = make_generator({0, 1, 256, 0, 0, 8, 0, 1}, {1});
        left.input_targets = {1};
        right.input_targets = {1};
        right.input_ports = {1};
        auto song = make_song({make_output({2, 3}), multictl, left, right});
        auto pattern = make_pattern(3, 4);
        cell(pattern, 0, 0) = note(60, 2);
        cell(pattern, 1, 0) = note(60, 3);
        cell(pattern, 2, 1) = control(1, 0x8000, 1);
        place(song, std::move(pattern), 0);
        Engine engine(shared(std::move(song)), {});
        engine.start();
        const auto sound = render(engine, 15000);
        CHECK(largest(sound.left) > 0.1F);
        CHECK(largest(sound.right) > 0.1F);
    }
}

TEST_CASE("a MultiSynth passes over links to controllers") {
    // It chooses an output by the note. If the link to a controller were one, every second note
    // would be missing.
    for (const int key : {60, 61}) {
        auto song = make_song({make_output({2}), make_misc("MultiSynth"),
                               make_generator({128, 1, 128, 0, 0, 8, 0, 1}, {1, 1})});
        std::vector<std::byte> options(8);
        options[4] = std::byte{1U << 6U};
        song.modules[1]->data = {{1, options, std::nullopt, std::nullopt}};
        song.modules[2]->input_targets = {0, 2};
        song.modules[2]->input_ports = {0, 1};
        auto pattern = make_pattern(1, 1);
        cell(pattern, 0, 0) = note(key, 1);
        place(song, std::move(pattern), 0);
        Engine engine(shared(std::move(song)), {});
        engine.start();
        CHECK(largest(render(engine, 5000).left) > 0.1F);
    }
}

TEST_CASE("solo on a MultiSynth lets its modules be heard") {
    auto song = with_notes({make_output({2, 3}), make_misc("MultiSynth"),
                            make_generator({128, 1, 0, 0, 0, 8, 0, 1}, {1}),
                            make_generator({128, 1, 256, 0, 0, 8, 0, 1})});
    cell(std::get<core::Pattern>(song.patterns[0].content), 0, 1) = note(60, 3);
    song.modules[1]->flags |= core::Module::flag_solo;
    Engine engine(shared(song), {});
    engine.start();
    const auto sound = render(engine, 20000);
    CHECK(largest(sound.left) > 0.1F);
    CHECK(largest(sound.right) == 0.0F);
}

TEST_CASE("notes end when the module that sent them is gone") {
    auto song =
        make_song({make_output({3}), make_misc("MultiSynth"), make_misc("MultiSynth", {}, {1}),
                   make_generator({128, 0, 128, 0, 0, 8, 0, 1}, {2})});
    auto pattern = make_pattern(1, 64);
    cell(pattern, 0, 0) = note(60, 1);
    place(song, std::move(pattern), 0);
    const auto after = [&](auto change) {
        Engine engine(shared(song), {});
        engine.start();
        CHECK(largest(render(engine, 5000).left) > 0.1F);
        auto next = song;
        change(next);
        const auto update = engine.prepare_update(shared(next));
        engine.apply(*update);
        static_cast<void>(render(engine, 5000));
        return largest(render(engine, 5000).left);
    };
    CHECK(after([](core::Project&) {}) > 0.1F);
    CHECK(after([](core::Project& next) { next.modules[1]->controllers = {100}; }) > 0.1F);
    CHECK(after([](core::Project& next) { next.modules[1].reset(); }) == 0.0F);
    CHECK(after([](core::Project& next) { next.modules[2].reset(); }) == 0.0F);
    CHECK(after([](core::Project& next) { next.modules[3]->inputs.clear(); }) == 0.0F);
    CHECK(after([](core::Project& next) { next.modules[2]->type = "Glide"; }) == 0.0F);
    CHECK(after([](core::Project& next) { next.patterns.clear(); }) == 0.0F);
}

TEST_CASE("a chain that multiplies events stays within its limits") {
    // Each step sends everything twice, which would make 2^20 notes.
    std::vector<core::Module> modules{make_output({21})};
    modules.push_back(make_misc("MultiSynth"));
    for (int i = 1; i < 20; ++i) {
        modules.push_back(make_misc("MultiSynth", {}, {i, i}));
    }
    modules.push_back(make_generator({128, 0, 128, 0, 0, 8, 0, 1}, {20}));
    Engine engine(shared(with_notes(std::move(modules))), {});
    engine.start();
    CHECK(largest(render(engine, 50000).left) < 1.0e4F);
}
