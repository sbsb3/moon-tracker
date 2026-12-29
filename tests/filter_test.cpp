// The parts of the Filter that SunVox 1.3b didn't have. The numbers come from SunVox 2.1.4d;
// docs/effect-modules.md says how they were measured.

#include "engine/module_factory.h"
#include "modules/module.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

using namespace tracker::modules;

namespace {

enum : std::size_t {
    volume,
    frequency,
    resonance,
    type,
    response,
    mode,
    impulse,
    mix,
    lfo_frequency,
    lfo_amplitude,
    set_lfo_phase,
    exponential,
    rolloff,
    lfo_unit,
    lfo_waveform
};

using Settings = std::vector<std::pair<std::size_t, std::int32_t>>;

std::unique_ptr<Module> make(const Settings& settings) {
    auto module = tracker::engine::create_module("Filter");
    REQUIRE(module);
    for (const auto& [number, value] : settings) {
        module->set_controller(number, value);
    }
    module->prepare(
        {.sample_rate = 44100, .max_frames = 65536, .smoothing_frames = 0, .noise = nullptr});
    return module;
}

std::vector<float> run(Module& module, const std::vector<float>& input,
                       std::span<const Event> events = {}, Timing timing = {}) {
    std::array<std::vector<float>, 2> output{std::vector<float>(input.size()),
                                             std::vector<float>(input.size())};
    static_cast<void>(module.process({.frames = static_cast<std::uint32_t>(input.size()),
                                      .timing = timing,
                                      .inputs = {input.data(), input.data()},
                                      .outputs = {output[0].data(), output[1].data()},
                                      .events = events}));
    return output[0];
}

/// The frames where a square LFO opens or closes a low-pass filter, found with a high tone.
std::vector<std::uint32_t> switches(const Settings& settings, std::span<const Event> events,
                                    Timing timing, std::uint32_t frames) {
    Settings all{{response, 256}, {frequency, 7000}, {lfo_amplitude, 256}, {lfo_waveform, 3}};
    all.insert(all.end(), settings.begin(), settings.end());
    const auto module = make(all);
    std::vector<float> input(frames);
    for (std::uint32_t i = 0; i < frames; ++i) {
        input[i] = i % 4 < 2 ? 1.0F : -1.0F;
    }
    const auto output = run(*module, input, events, timing);
    std::vector<std::uint32_t> result;
    bool open = true;
    for (std::uint32_t i = 40; i + 40 < frames; ++i) {
        // The filter can hold a constant level when it closes, which doesn't count.
        const bool now = std::fabs(output[i] - output[i + 2]) > 0.1F;
        if (now != open) {
            result.push_back(i);
            open = now;
        }
    }
    return result;
}

} // namespace

TEST_CASE("the Filter's later settings sound as in SunVox") {
    struct Row {
        Settings settings;
        std::array<float, 3> levels; ///< At frames 2, 10 and 30 after a click.
    };
    const std::array rows{
        Row{{{frequency, 5000}, {resonance, 800}, {rolloff, 1}},
            {0.0482432F, -0.0626621F, -0.0000169F}},
        Row{{{frequency, 5000}, {resonance, 800}, {type, 1}, {rolloff, 3}},
            {-0.1109373F, 0.0220775F, -0.0004343F}},
        Row{{{frequency, 7000}, {resonance, 300}, {exponential, 1}},
            {0.2387602F, -0.0164747F, -0.0000084F}},
        Row{{{frequency, 2983},
             {lfo_amplitude, 200},
             {lfo_frequency, 0},
             {lfo_waveform, 1},
             {set_lfo_phase, 81}},
            {0.2182355F, 0.0031608F, 0.0000005F}},
        Row{{{frequency, 13000}, {lfo_amplitude, 200}, {lfo_frequency, 0}, {lfo_waveform, 3}},
            {0.1883352F, -0.0000626F, -0.0000341F}},
        Row{{{volume, 128}, {frequency, 6000}, {mix, 15}}, {0.0107196F, -0.0000026F, 0.0000000F}}};
    for (std::size_t i = 0; i < rows.size(); ++i) {
        CAPTURE(i);
        auto settings = rows[i].settings;
        settings.emplace_back(response, 256);
        const auto module = make(settings);
        std::vector<float> input(3100);
        input[3000] = 1.0F; // The settings have arrived by then.
        const auto output = run(*module, input);
        constexpr std::array<std::size_t, 3> frames{2, 10, 30};
        for (std::size_t k = 0; k < frames.size(); ++k) {
            CHECK(std::fabs(output[3000 + frames[k]] - rows[i].levels[k]) < 1.0e-6F);
        }
    }
}

TEST_CASE("the Filter's LFO keeps to its units") {
    constexpr Timing timing{.tick_length = 225792, .ticks_per_line = 6}; // 125 BPM.
    const std::array restart{
        Event{.type = EventType::controller, .controller = set_lfo_phase, .automation = 0}};
    const auto half_cycle = [&](std::int32_t unit, std::int32_t value) {
        const auto frames =
            switches({{lfo_unit, unit}, {lfo_frequency, value}}, restart, timing, 30000);
        REQUIRE(frames.size() >= 3);
        return static_cast<double>(frames[2] - frames[0]) / 2.0;
    };
    // Up to one step of the LFO may be missing.
    CHECK(std::fabs(half_cycle(0, 256) - 3520) < 8);
    CHECK(std::fabs(half_cycle(1, 100) - 2205) < 46);
    CHECK(std::fabs(half_cycle(2, 20) - 1102.5) < 46);
    CHECK(std::fabs(half_cycle(3, 12) - 5292) < 222);
    CHECK(std::fabs(half_cycle(4, 2) - 5292) < 222);
    CHECK(std::fabs(half_cycle(5, 4) - 5292) < 222);
    CHECK(std::fabs(half_cycle(6, 6) - 5292) < 222);
}

TEST_CASE("a note starts the Filter's LFO again") {
    const auto first_switch = [](std::vector<Event> events) {
        const auto frames = switches({{lfo_frequency, 256}}, events, {}, 12000);
        REQUIRE(!frames.empty());
        return frames.front();
    };
    const auto without = first_switch({});
    const auto with = first_switch({{.type = EventType::note_on, .offset = 2200}});
    CHECK(without > 3400);
    CHECK(without < 3800);
    CHECK(with == without + 2200);
}

TEST_CASE("the Filter starts at its settings, without an impulse") {
    const Settings settings{{volume, 128}, {frequency, 1000}, {resonance, 700}, {response, 10}};
    const auto click = [&](const Settings& extra, std::size_t frame) {
        auto all = settings;
        all.insert(all.end(), extra.begin(), extra.end());
        std::vector<float> input(frame + 200);
        input[frame] = 1.0F;
        auto output = run(*make(all), input);
        output.erase(output.begin(), output.begin() + static_cast<std::ptrdiff_t>(frame));
        return output;
    };
    const auto at_once = click({}, 0);
    CHECK(at_once == click({}, 30000));
    CHECK(at_once == click({{impulse, 9000}}, 0));
}

TEST_CASE("what a closed Filter lets through fades or stays") {
    const auto closed = [](std::int32_t kind) {
        const auto module = make({{response, 256}, {type, kind}});
        static_cast<void>(run(*module, std::vector<float>(1000, 0.5F)));
        const std::array close{Event{.type = EventType::controller, .controller = frequency}};
        auto input = std::vector<float>(2000, 0.5F);
        std::fill(input.begin() + 1000, input.end(), 0.0F);
        return run(*module, input, close);
    };
    const auto low = closed(0);
    CHECK(std::fabs(low[1000] - low[999] * 255.0F / 256.0F) < 1.0e-5F);
    CHECK(low[1100] > 0.0001F);
    CHECK(std::fabs(low[1356] / low[1100] - std::pow(255.0F / 256.0F, 256.0F)) < 1.0e-3F);
    const auto high = closed(1);
    CHECK(std::fabs(high[1100]) > 0.4F);
    CHECK(high[1900] == high[1100]);
}
