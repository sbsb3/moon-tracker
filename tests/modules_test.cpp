// Properties that every module must have, and details of single modules that the comparison with
// the archived engine doesn't cover.

#include "engine/engine.h"
#include "engine/module_factory.h"
#include "formats/sunvox_import.h"
#include "tests/allocation_counter.h"
#include "tests/event_recorder.h"
#include "tests/playback_songs.h"
#include "tests/sunvox_builder.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <ostream> // doctest prints strings with it.
#include <random>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace tracker::modules;
using tracker::engine::create_module;
using tracker::engine::module_types;
namespace tests = tracker::tests;

namespace {

/// Returns what the module can't use.
std::vector<std::string> load(Module& module, const std::vector<tracker::core::ModuleData>& data) {
    std::vector<DataBlock> blocks;
    for (const auto& block : data) {
        blocks.push_back({block.index, block.bytes});
    }
    std::vector<std::string> issues;
    module.load_data(blocks, issues);
    return issues;
}

using Stereo = std::array<std::vector<float>, max_channels>;

std::unique_ptr<Module> make(std::string_view type, std::uint32_t rate = 44100,
                             std::uint32_t smoothing = 0) {
    auto module = create_module(type);
    REQUIRE(module);
    if (type == "Sampler") {
        // An endless sound, with an envelope that ends after the release.
        tracker::tests::InstrumentData instrument;
        instrument.samples = {{.format = 1,
                               .stereo = true,
                               .frames = 3000,
                               .loop = 2,
                               .loop_start = 100,
                               .loop_length = 2900}};
        instrument.volume = {.flags = 3, .points = {{0, 20}, {5, 64}, {9, 0}}, .sustain = 1};
        instrument.vibrato_depth = 5;
        instrument.vibrato_rate = 20;
        CHECK(load(*module, tracker::tests::instrument_data(instrument)).empty());
    }
    if (type == "Vorbis player") {
        CHECK(load(*module, tests::vorbis_data()).empty());
        module->set_controller(5, 3);
        module->set_controller(6, 1);
    }
    if (type == "MetaModule") {
        // It passes notes on to a Generator and out again. Its own pattern plays both.
        auto song = tests::make_song({tests::make_output({1, 2}),
                                      tests::make_module("MultiSynth", 0x08, {}, {}),
                                      tests::make_generator({}, {1})});
        auto pattern = tests::make_pattern(1, 4);
        tests::cell(pattern, 0, 0) = tests::note(61, 1);
        tests::cell(pattern, 0, 2) = tests::note(61, 0);
        tests::place(song, std::move(pattern), 0);
        CHECK(load(*module, tests::metamodule_data(song, {}, {{2, 1}, {2, 2}})).empty());
        module->set_controller(2, 1);
    }
    if (type == "Pitch Detector") {
        module->set_controller(0, 3); // The only algorithm that always finds a note in noise.
    }
    if (type == "WaveShaper") {
        // A curve that folds, and isn't zero in the middle.
        std::vector<std::byte> curve(512);
        for (std::size_t i = 0; i < 256; ++i) {
            const auto point = static_cast<std::uint16_t>(i * 1777);
            curve[i * 2] = static_cast<std::byte>(point & 0xFFU);
            curve[i * 2 + 1] = static_cast<std::byte>(point >> 8U);
        }
        CHECK(load(*module, {{0, curve, std::nullopt, std::nullopt}}).empty());
    }
    if (type == "MultiCtl") {
        // The whole range of controller 1, for the first module that it is linked to.
        std::vector<std::byte> target(32);
        target[5] = std::byte{0x80};
        target[8] = std::byte{1};
        CHECK(load(*module, {{0, target, std::nullopt, std::nullopt}}).empty());
    }
    auto noise = std::make_shared<NoiseTable>();
    noise->fill(64);
    module->prepare(
        {.sample_rate = rate, .max_frames = 4096, .smoothing_frames = smoothing, .noise = noise});
    return module;
}

/// Renders in blocks of a fixed size. Events are given to the block in which they happen.
/// What the module sends goes to `recorder`, with offsets from the start of the whole.
Stereo render(Module& module, const Stereo& input, const std::vector<Event>& events,
              std::uint32_t block, tests::EventRecorder* recorder = nullptr) {
    const auto total = static_cast<std::uint32_t>(input[0].size());
    Stereo output{std::vector<float>(total), std::vector<float>(total)};
    auto next = events.begin();
    for (std::uint32_t done = 0; done < total; done += block) {
        const std::uint32_t frames = std::min(block, total - done);
        std::vector<Event> now;
        for (; next != events.end() && next->offset < done + frames; ++next) {
            now.push_back(*next);
            now.back().offset -= done;
        }
        const auto sent = recorder != nullptr ? recorder->sent.size() : 0;
        const unsigned channels =
            module.process({.frames = frames,
                            .inputs = {input[0].data() + done, input[1].data() + done},
                            .outputs = {output[0].data() + done, output[1].data() + done},
                            .events = now,
                            .event_output = recorder,
                            .outside = {input[0].data() + done, input[1].data() + done}});
        for (auto i = sent; recorder != nullptr && i < recorder->sent.size(); ++i) {
            CHECK(recorder->sent[i].event.offset <= frames);
            recorder->sent[i].event.offset += done;
        }
        for (std::size_t c = 0; c < max_channels; ++c) {
            auto* const samples = output[c].data() + done;
            if (channels == 0) {
                std::fill_n(samples, frames, 0.0F);
            } else if (channels == 1 && c == 1) {
                std::copy_n(output[0].data() + done, frames, samples);
            }
        }
    }
    return output;
}

Stereo noise(std::size_t frames, float level = 1.0F) {
    std::mt19937 generator(1);
    Stereo result;
    for (auto& channel : result) {
        for (std::size_t i = 0; i < frames; ++i) {
            channel.push_back((static_cast<float>(generator() % 65536) / 32768.0F - 1.0F) * level);
        }
    }
    return result;
}

Stereo silence(std::size_t frames) {
    return {std::vector<float>(frames), std::vector<float>(frames)};
}

float largest(std::span<const float> samples) {
    float result = 0.0F;
    for (const float sample : samples) {
        result = std::max(result, std::isfinite(sample) ? std::fabs(sample) : 1.0e30F);
    }
    return result;
}

Event note_on(NoteId note, std::int32_t key, std::uint32_t offset = 0) {
    return {.type = EventType::note_on,
            .offset = offset,
            .value = pitch_base - key * 256,
            .velocity = max_velocity,
            .note = note,
            .key = key};
}

Event change(std::size_t controller, std::int32_t value, std::uint32_t offset = 0) {
    return {.type = EventType::controller,
            .controller = static_cast<std::uint16_t>(controller),
            .offset = offset,
            .value = value};
}

/// Notes and random changes of all controllers, at any frame.
std::vector<Event> random_events(const Module& module, std::uint32_t frames, std::uint32_t seed) {
    std::mt19937 generator(seed);
    const auto infos = module.controllers();
    std::vector<Event> events;
    NoteId note = 0;
    for (std::uint32_t offset = 0; offset < frames;
         offset += static_cast<std::uint32_t>(generator() % 700)) {
        switch (generator() % 8) {
        case 0:
        case 1:
        case 2:
            events.push_back(note_on(++note, static_cast<std::int32_t>(generator() % 127), offset));
            break;
        case 3:
            events.push_back({.type = EventType::note_off, .offset = offset, .note = note});
            break;
        case 4:
            events.push_back(
                {.type = generator() % 8 == 0 ? EventType::stop : EventType::all_notes_off,
                 .offset = offset});
            break;
        default: {
            const auto index = generator() % infos.size();
            const auto automation = static_cast<std::int32_t>(generator() % 0x8001);
            const auto& info = infos[index];
            auto event = change(index,
                                info.scaling == Scaling::level
                                    ? info.from_automation(automation)
                                    : info.min + automation % (info.max - info.min + 1),
                                offset);
            event.automation = automation;
            events.push_back(event);
        }
        }
    }
    return events;
}

} // namespace

TEST_CASE("every module can be created") {
    std::set<std::string_view> ids;
    CHECK(module_types().size() == 41);
    CHECK(std::ranges::is_sorted(module_types(), [](std::string_view a, std::string_view b) {
        return std::ranges::lexicographical_compare(a, b, {}, tolower, tolower);
    }));
    for (const auto type : module_types()) {
        CAPTURE(type);
        const auto module = create_module(type);
        REQUIRE(module);
        CHECK(module->descriptor().sunvox_type == type);
        CHECK(ids.insert(module->descriptor().id).second);
        std::set<std::string_view> controller_ids;
        for (std::size_t i = 0; i < module->controllers().size(); ++i) {
            const auto& info = module->controllers()[i];
            if (info.option.count == 0) {
                CHECK(info.sunvox_number == i + 1);
            } else {
                CHECK((info.sunvox_number == 0 || info.sunvox_number > 0x6F));
            }
            CHECK((info.zero == 0 || info.contains(info.zero)));
            CHECK(controller_ids.insert(info.id).second);
            CHECK(info.contains(info.initial));
            CHECK(module->controller(i) == info.initial);
        }
    }
}

TEST_CASE("without a free voice, only the synths of newer songs take a released one first") {
    // Whether the first or the second of four notes still sounds after a fifth one began: only then
    // does its velocity change anything.
    const auto sounds = [](std::string_view type, std::size_t option, bool old, NoteId note) {
        const auto play = [&](bool silenced) {
            const auto module = make(type);
            if (type == "Sampler") {
                // Not one of 1.3b, which always has the old order. It sounds on after its end.
                tests::InstrumentData instrument;
                instrument.samples = {{.frames = 3000, .loop = 1, .loop_length = 3000}};
                instrument.fine = {{.flags = 3, .points = {{0, 32768}, {200, 0}}}, {}, {}};
                CHECK(load(*module, tests::instrument_data(instrument)).empty());
                module->prepare({.sample_rate = 44100, .max_frames = 4096, .noise = {}});
            }
            for (std::size_t i = 0; i < module->controllers().size(); ++i) {
                const auto id = module->controllers()[i].id;
                if (id == "polyphony") {
                    module->set_controller(i, 4);
                } else if (id == "release") { // Not the Sampler's, which has an envelope.
                    module->set_controller(i, type == "Sampler" ? 32768 : 256);
                }
            }
            module->set_controller(option, old ? 1 : 0);
            std::vector<Event> events{note_on(1, 40), note_on(2, 45), note_on(3, 50),
                                      note_on(4, 55)};
            events.push_back({.type = EventType::note_off, .offset = 400, .note = 2});
            events.push_back(note_on(5, 60, 401));
            if (silenced) {
                events.push_back(
                    {.type = EventType::velocity, .offset = 402, .velocity = 0, .note = note});
            }
            return render(*module, silence(1500), events, 500);
        };
        return play(true) != play(false);
    };
    const auto imported = [](std::string_view type, const ControllerInfo& option,
                             std::int32_t version) {
        const auto song = tracker::formats::import_sunvox(tests::SunvoxBuilder()
                                                              .chunk("SVOX")
                                                              .values("BVER", {version})
                                                              .values("SFFF", {8})
                                                              .text("STYP", type)
                                                              .chunk("SEND")
                                                              .file());
        REQUIRE(song.value);
        return tracker::engine::stored_value(*song.value->modules.at(0), option);
    };
    int count = 0;
    for (const auto type : module_types()) {
        const auto infos = create_module(type)->controllers();
        const auto option = std::ranges::find(infos, "old_voices", &ControllerInfo::id);
        if (option == infos.end()) {
            continue;
        }
        CAPTURE(type);
        ++count;
        const auto index = static_cast<std::size_t>(option - infos.begin());
        CHECK(sounds(type, index, false, 1));
        CHECK_FALSE(sounds(type, index, false, 2));
        CHECK_FALSE(sounds(type, index, true, 1));
        CHECK(sounds(type, index, true, 2));
        CHECK(imported(type, *option, 0x02010300) == 1);
        CHECK(imported(type, *option, 0x02010301) == 0);
    }
    CHECK(count == 6); // Analog Generator, FM, FMX, Generator, Sampler and SpectraVoice.
}

TEST_CASE("effects can begin again as if they were new, without allocating") {
    constexpr std::uint32_t frames = 6000;
    const auto input = noise(frames, 0.5F);
    int count = 0;
    for (const auto type : module_types()) {
        const auto module = create_module(type);
        if (module->descriptor().category != Category::effect) {
            continue;
        }
        CAPTURE(type);
        const auto fresh = create_module(type);
        // A Filter moves slowly to its settings after prepare(), but not after beginning again.
        const bool settles = type == "Filter";
        for (auto* one : {module.get(), fresh.get()}) {
            one->prepare({.sample_rate = 44100,
                          .max_frames = 256,
                          .smoothing_frames = 0,
                          .noise = std::make_shared<NoiseTable>()});
        }
        if (settles) {
            REQUIRE(fresh->begin_again());
        }
        const auto expected = render(*fresh, input, {}, 256);
        static_cast<void>(render(*module, input, {}, 256));
        const auto before = tests::thread_allocation_count();
        const bool began = module->begin_again();
        CHECK(tests::thread_allocation_count() == before);
        REQUIRE(began);
        const bool same = render(*module, input, {}, 256) == expected;
        CHECK(same);
        ++count;
    }
    CHECK(count == 20);
}

TEST_CASE("modules don't depend on the block size, at any rate and with events at any frame") {
    constexpr std::uint32_t frames = 30000;
    const auto input = noise(frames, 0.5F);
    for (const auto type : module_types()) {
        for (const std::uint32_t rate : {8000U, 44100U, 48000U, 192000U}) {
            for (std::uint32_t seed = 1; seed <= 3; ++seed) {
                CAPTURE(type);
                CAPTURE(rate);
                CAPTURE(seed);
                std::vector<std::vector<tests::SentEvent>> sent;
                const auto play = [&](std::uint32_t block) {
                    const auto module = make(type, rate, rate / 200);
                    tests::EventRecorder recorder({0, 1, 5});
                    auto sound = render(*module, input, random_events(*module, frames, seed), block,
                                        &recorder);
                    sent.push_back(std::move(recorder.sent));
                    return sound;
                };
                const auto whole = play(4096);
                CHECK(largest(whole[0]) < 1.0e4F);
                CHECK(largest(whole[1]) < 1.0e4F);
                const bool same = play(1) == whole && play(77) == whole;
                CHECK(same);
                const bool same_events = sent[1] == sent[0] && sent[2] == sent[0];
                CHECK(same_events);
                CHECK(sent[0].empty() != create_module(type)->descriptor().sends_events);
            }
        }
    }
}

TEST_CASE("stopping an effect clears what it remembers") {
    for (const auto* type :
         {"Delay", "Echo", "Loop", "Flanger", "Filter", "Vocal filter", "Reverb"}) {
        CAPTURE(type);
        const auto module = make(type);
        static_cast<void>(render(*module, noise(20000), {}, 512));
        const auto after = render(*module, silence(50000), {{.type = EventType::stop}}, 512);
        CHECK(largest(after[0]) == 0.0F);
        CHECK(largest(after[1]) == 0.0F);
    }
}

TEST_CASE("the Delay repeats a sample after the time set for each channel") {
    const auto module = make("Delay"); // The buffer has 689 frames.
    auto input = silence(1000);
    input[0][0] = 1.0F;
    input[1][0] = 0.5F;
    const auto output = render(*module, input, {}, 1000);
    CHECK(output[0][0] == 1.0F);
    CHECK(output[0][344] == 1.0F);
    CHECK(output[1][430] == 0.5F);
    CHECK(std::count(output[0].begin(), output[0].end(), 0.0F) == 998);
}

TEST_CASE("Echo repetitions fade and alternate between the channels") {
    const auto module = make("Echo", 8000);
    auto input = silence(20000);
    input[0][0] = 1.0F;
    input[1][0] = 1.0F;
    const auto output = render(*module, input, {}, 512);
    CHECK(output[0][8000] == 0.5F);
    CHECK(output[0][16000] == 0.25F);
    CHECK(output[1][4000] == 0.5F);
    CHECK(output[1][12000] == 0.25F);
    CHECK(output[1][8000] == 0.0F);
}

TEST_CASE("the Loop follows the tempo") {
    const auto module = make("Loop");
    module->set_controller(3, 1); // One repeat.
    const auto input = noise(1200);
    Stereo output = silence(1200);
    // A line of 256 frames; the default is two lines.
    CHECK(module->process({.frames = 1200,
                           .timing = {.tick_length = 64 * 256, .ticks_per_line = 4},
                           .inputs = {input[0].data(), input[1].data()},
                           .outputs = {output[0].data(), output[1].data()},
                           .events = {}}) == 2);
    CHECK(output[0][300] == input[0][300]);
    CHECK(output[0][512 + 300] == input[0][300]);
    CHECK(output[0][1024 + 100] == input[0][1024 + 100]); // Records again.
}

TEST_CASE("the LFO takes its phase from the change before scaling") {
    const auto level_at = [](std::int32_t automation) {
        const auto module = make("LFO");
        auto event = change(5, automation / 128);
        event.automation = automation;
        const Stereo input{std::vector<float>{1.0F}, std::vector<float>{1.0F}};
        return render(*module, input, {event}, 1)[0][0];
    };
    CHECK(level_at(0) < 0.01F); // A cycle starts at its quietest.
    CHECK(level_at(0x4000) == 1.0F);
    CHECK(level_at(0x1000) != level_at(0x1040)); // The same if scaled.
}

TEST_CASE("the FM sounds at the same pitch at every rate") {
    for (const std::uint32_t rate : {22050U, 44100U, 48000U, 96000U}) {
        CAPTURE(rate);
        const auto module = make("FM", rate);
        module->set_controller(1, 0); // No modulation leaves a sine.
        // Zero-based note 69 is about 880 Hz here, and the FM plays it an octave lower.
        const auto sound = render(*module, silence(rate), {note_on(1, 69)}, 512);
        int cycles = 0;
        for (std::size_t i = 1; i < sound[0].size(); ++i) {
            cycles += sound[0][i - 1] < 0.0F && sound[0][i] >= 0.0F ? 1 : 0;
        }
        CHECK(std::abs(cycles - 440) <= 2);
    }
}

TEST_CASE("the FM copes with the shortest envelopes") {
    // The sanitizers check the arithmetic. Every stage is 0 or 1 long.
    for (int lengths = 0; lengths < 64; ++lengths) {
        const auto module = make("FM");
        module->set_controller(1, 256);
        constexpr std::array<std::size_t, 6> stages{6, 7, 9, 10, 11, 13};
        for (std::size_t i = 0; i < stages.size(); ++i) {
            module->set_controller(stages[i], lengths >> i & 1);
        }
        const auto sound =
            render(*module, silence(3000),
                   {note_on(1, 60), {.type = EventType::note_off, .offset = 1000, .note = 1}}, 256);
        CHECK(largest(sound[0]) > 0.0F);
        CHECK(largest(std::span(sound[0]).subspan(2000)) == 0.0F);
    }
}

TEST_CASE("a Kicker's last frame is never played, whatever else sounds") {
    // Full volume until the end makes the last frame easy to see.
    const auto end_of_note = [](bool with_another) {
        const auto module = make("Kicker");
        module->set_controller(5, 1024);
        module->set_controller(7, 2);
        const Event silent{.type = EventType::velocity, .velocity = 0, .note = 2};
        const auto events = with_another
                                ? std::vector<Event>{note_on(2, 40), silent, note_on(1, 60)}
                                : std::vector<Event>{note_on(1, 60)};
        const auto sound = render(*module, silence(20000), events, 256);
        std::size_t end = sound[0].size();
        while (end > 0 && sound[0][end - 1] == 0.0F) {
            --end;
        }
        return end;
    };
    CHECK(end_of_note(false) > 1000);
    CHECK(end_of_note(true) == end_of_note(false));
}

TEST_CASE("volume changes of effects are smoothed if asked") {
    for (const auto* type : {"Distortion", "Loop", "LFO", "Echo", "Delay", "Flanger", "Reverb"}) {
        CAPTURE(type);
        const Stereo input{std::vector<float>(300, 0.5F), std::vector<float>(300, 0.5F)};
        const auto step = [&](std::uint32_t smoothing) {
            const auto module = make(type, 44100, smoothing);
            // Without its power, the LFO only sets the volume, and without its wet part, the
            // Flanger too.
            const auto start = std::string_view(type) == "LFO"       ? change(2, 0)
                               : std::string_view(type) == "Flanger" ? change(1, 0)
                                                                     : change(99, 0);
            const auto sound = render(*module, input, {start, change(0, 0, 100)}, 300);
            CHECK(std::fabs(sound[0][250]) < 0.01F);
            return std::fabs(sound[0][100] - sound[0][99]);
        };
        CHECK(step(0) > 0.3F);
        CHECK(step(100) < 0.02F);
    }
}

TEST_CASE("the Filter's types keep and remove the right frequencies") {
    // The loudest sample once a sine has settled.
    const auto level = [](std::int32_t type, std::int32_t mode, double hertz) {
        const auto module = make("Filter");
        module->set_controller(1, 1000);
        module->set_controller(3, type);
        module->set_controller(5, mode);
        auto input = silence(20000);
        for (std::size_t i = 0; i < input[0].size(); ++i) {
            input[0][i] = static_cast<float>(
                std::sin(2.0 * 3.14159265358979 * hertz * static_cast<double>(i) / 44100.0));
        }
        input[1] = input[0];
        const auto output = render(*module, input, {}, 512);
        return largest(std::span(output[0]).subspan(10000));
    };
    for (std::int32_t mode = 0; mode < 4; ++mode) {
        CAPTURE(mode);
        CHECK(level(0, mode, 50) > 0.9F);
        CHECK(level(0, mode, 10000) < 0.05F);
        CHECK(level(1, mode, 50) < 0.05F);
        CHECK(level(1, mode, 10000) > 0.7F);
        CHECK(level(2, mode, 50) < 0.2F);
        CHECK(level(2, mode, 10000) < 0.2F);
        CHECK(level(2, mode, mode < 2 ? 1000 : 500) > 0.5F);
        CHECK(level(3, mode, 50) > 0.9F);
        CHECK(level(3, mode, mode < 2 ? 1000 : 500) < 0.2F);
    }
}

TEST_CASE("the Filter's volume moves at its next tick, and smoothly if asked") {
    const Stereo input{std::vector<float>(600, 0.5F), std::vector<float>(600, 0.5F)};
    const auto step = [&](std::uint32_t smoothing) {
        const auto module = make("Filter", 44100, smoothing);
        const auto sound = render(*module, input, {change(0, 0, 100)}, 600);
        CHECK(std::fabs(sound[0][219]) > 0.4F);
        CHECK(std::fabs(sound[0][550]) < 0.01F);
        return std::fabs(sound[0][220] - sound[0][219]); // A tick lasts 220 frames.
    };
    CHECK(step(0) > 0.3F);
    CHECK(step(100) < 0.02F);
}

TEST_CASE("an impulse moves the Filter's frequency only once") {
    const auto module = make("Filter");
    static_cast<void>(render(*module, silence(10), {change(6, 5000)}, 10));
    CHECK(module->controller(6) == 0);
}

TEST_CASE("the Vocal filter leaves out formants that the sample rate can't hold") {
    // The highest is at 4950 Hz.
    const auto module = make("Vocal filter", 8000);
    module->set_controller(2, 256);
    const auto output = render(*module, noise(80000), {}, 512);
    CHECK(largest(output[0]) > 0.01F);
    CHECK(largest(output[0]) < 10.0F);
}

TEST_CASE("the Reverb fades, removes a constant offset, and holds its sound when frozen") {
    const auto tail = [](bool frozen) {
        const auto module = make("Reverb");
        auto input = noise(200000);
        for (auto& channel : input) {
            std::fill(channel.begin() + 10000, channel.end(), 0.0F);
        }
        std::vector<Event> events{change(2, 0)}; // The shortest reverberation.
        if (frozen) {
            events.push_back(change(5, 1, 10000));
        }
        const auto output = render(*module, input, events, 512);
        return largest(std::span(output[0]).subspan(190000));
    };
    CHECK(tail(false) < 1.0e-3F);
    CHECK(tail(true) > 1.0e-2F);

    const auto module = make("Reverb");
    const Stereo constant{std::vector<float>(200000, 1.0F), std::vector<float>(200000, 1.0F)};
    const auto output = render(*module, constant, {change(0, 0), change(2, 0)}, 512);
    CHECK(largest(output[0]) > 0.1F);
    CHECK(largest(std::span(output[0]).subspan(190000)) < 1.0e-3F);
}

TEST_CASE("a Sampler's envelope can come from its points alone") {
    const auto play = [](bool stored_levels) {
        const auto module = create_module("Sampler");
        tests::InstrumentData instrument;
        instrument.samples = {{.frames = 40000}};
        instrument.volume.flags = 1;
        instrument.volume.points = {{0, 64}, {7, 3}, {20, 50}, {30, 0}};
        instrument.panning.flags = 1;
        instrument.panning.points = {{0, 0}, {15, 64}, {40, 20}};
        instrument.stored_levels = stored_levels;
        CHECK(load(*module, tests::instrument_data(instrument)).empty());
        module->prepare({});
        return render(*module, silence(40000), {note_on(1, 60)}, 512);
    };
    const auto stored = play(true);
    const auto computed = play(false);
    CHECK(largest(stored[0]) > 0.1F);
    CHECK(largest(stored[1]) > 0.1F);
    float difference = 0.0F;
    for (std::size_t i = 0; i < stored[0].size(); ++i) {
        difference = std::max({difference, std::fabs(stored[0][i] - computed[0][i]),
                               std::fabs(stored[1][i] - computed[1][i])});
    }
    CHECK(difference < 0.005F); // The levels are rounded differently.
    CHECK(largest(std::span(computed[0]).subspan(32 * 918)) == 0.0F);
}

TEST_CASE("a Sampler's voice survives a turn exactly at the end of its sample") {
    const auto module = create_module("Sampler");
    tests::InstrumentData instrument;
    instrument.samples = {
        {.frames = 64, .loop = 2, .loop_start = 0, .loop_length = 64, .relative_note = 0}};
    CHECK(load(*module, tests::instrument_data(instrument)).empty());
    module->prepare({.sample_rate = 33452, .noise = nullptr}); // Note 72 plays one frame per frame.
    const auto sound = render(*module, silence(1000), {note_on(1, 72)}, 100);
    CHECK(sound[0][10] == sound[0][127 - 9]); // The way back.
    CHECK(largest(std::span(sound[0]).subspan(900)) > 0.1F);
}

TEST_CASE("the Sampler starts at an offset, at most at the last frame") {
    const auto play = [](std::int32_t offset, EventType type = EventType::sample_offset) {
        const auto module = create_module("Sampler");
        tests::InstrumentData instrument;
        instrument.samples = {{.frames = 2000}};
        CHECK(load(*module, tests::instrument_data(instrument)).empty());
        module->prepare({.sample_rate = 33452, .noise = nullptr});
        return render(*module, silence(3000),
                      {note_on(1, 72), {.type = type, .value = offset, .note = 1}}, 1000)[0];
    };
    const auto length = [](const std::vector<float>& sound) {
        return sound.rend() -
               std::find_if(sound.rbegin(), sound.rend(), [](float x) { return x != 0.0F; });
    };
    CHECK(std::abs(length(play(0)) - 2000) < 5);
    CHECK(std::abs(length(play(512)) - 1488) < 5);
    CHECK(length(play(1 << 24)) <= 1);
    CHECK(std::abs(length(play(automation_max / 4, EventType::relative_offset)) - 1500) < 5);
    CHECK(length(play(automation_max, EventType::relative_offset)) <= 1);
}

TEST_CASE("the Sampler reports what it can't use, and damaged data is harmless") {
    tests::InstrumentData instrument;
    instrument.samples = {{.frames = 100}, {.frames = 100}};
    auto data = tests::instrument_data(instrument);
    data[3].bytes[14] = std::byte{0x30}; // No such format.
    const auto module = create_module("Sampler");
    CHECK(load(*module, data) == std::vector<std::string>{"sample 1 is damaged"});
    instrument.samples = {{.frames = 100}, {.frames = 100}};
    data = tests::instrument_data(instrument);
    data[0].bytes.resize(100);
    CHECK(load(*module, data) == std::vector<std::string>{"the instrument is damaged"});

    std::mt19937 generator(1);
    int audible = 0;
    for (int i = 0; i < 300; ++i) {
        data = tests::instrument_data(instrument);
        for (auto& block : data) {
            for (auto& byte : block.bytes) {
                if (generator() % 4 == 0) {
                    byte = static_cast<std::byte>(generator());
                }
            }
            if (generator() % 8 == 0) {
                block.bytes.resize(generator() % (block.bytes.size() + 1));
            }
        }
        data[0].bytes[29] = std::byte{0};
        static_cast<void>(load(*module, data));
        module->prepare({});
        const auto sound =
            render(*module, silence(8000),
                   random_events(*module, 8000, static_cast<std::uint32_t>(generator())), 512);
        const float level = std::max(largest(sound[0]), largest(sound[1]));
        CHECK(level < 1.0e8F);
        audible += level > 0.0F ? 1 : 0;
    }
    CHECK(audible > 50);
}

TEST_CASE("a SpectraVoice's harmonic has the right frequency, and changes need a preparation") {
    const auto module = make("SpectraVoice");
    const auto frequency = [&] {
        const auto sound = render(*module, silence(44100), {note_on(1, 72)}, 512);
        int cycles = 0;
        for (std::size_t i = 1; i < sound[0].size(); ++i) {
            cycles += sound[0][i - 1] < 0.0F && sound[0][i] >= 0.0F ? 1 : 0;
        }
        return cycles;
    };
    // Note 72 plays the wave at 33452 steps per second.
    constexpr int normal = 1098 * 33452 / 44100;
    CHECK(std::abs(frequency() - normal) < 20);
    static_cast<void>(render(*module, silence(10), {change(9, 2196)}, 10));
    CHECK(std::abs(frequency() - normal) < 20);
    module->prepare({});
    CHECK(std::abs(frequency() - 2 * normal) < 20);
}

TEST_CASE("the SpectraVoice reads its harmonics") {
    const auto module = create_module("SpectraVoice");
    CHECK(load(*module, tests::harmonic_data({{440, 100, 7, 2}, {500, 90, 8, 19}})) ==
          std::vector<std::string>{"harmonic type 19 isn't supported; using a half sine"});
    module->prepare({});
    static_cast<void>(render(*module, silence(10), {change(8, 1)}, 10));
    CHECK(module->controller(9) == 500);
    CHECK(module->controller(10) == 90);
    CHECK(module->controller(11) == 8);
    static_cast<void>(render(*module, silence(10), {change(8, 0)}, 10));
    CHECK(module->controller(12) == 2);

    auto damaged = tests::harmonic_data({{65535, 255, 255, 5}});
    damaged[2].bytes.resize(3);
    CHECK(load(*module, damaged) == std::vector<std::string>{"the harmonics are damaged"});
    module->prepare({});
    CHECK(largest(render(*module, silence(5000), {note_on(1, 60)}, 512)[0]) <= 1.0F);

    // Without any sound in the spectrum, the original plays a constant.
    CHECK(load(*module, tests::harmonic_data({})).empty());
    module->prepare({});
    CHECK(largest(render(*module, silence(5000), {note_on(1, 60)}, 512)[0]) == 0.0F);
}

TEST_CASE("a long chain of amplifying effects doesn't overflow") {
    using namespace tracker;
    std::vector<core::Module> modules{tests::make_output({1})};
    constexpr int count = 300;
    for (int i = 1; i <= count; ++i) {
        // Twice the volume each.
        modules.push_back(tests::make_effect("Distortion", {256, 0, 0, 16, 44100}, {i + 1}));
    }
    modules.push_back(tests::make_generator());
    auto song = tests::make_song(std::move(modules));
    auto pattern = tests::make_pattern(1, 4);
    tests::cell(pattern, 0, 0) = tests::note(60, count + 1);
    tests::place(song, std::move(pattern), 0);
    engine::Engine engine(std::make_shared<const core::Project>(std::move(song)), {});
    engine.start();
    std::vector<float> left(5000);
    std::vector<float> right(5000);
    engine.render(left, right);
    CHECK(largest(left) > 1.0F);
    CHECK(largest(left) < 1.0e8F);
}
