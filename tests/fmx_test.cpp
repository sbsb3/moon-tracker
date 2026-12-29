// The FMX against SunVox 2.1.4d, whose figures these are; docs/fmx.md says how they were measured.

#include "modules/fmx.h"

#include <doctest/doctest.h>

#include <ostream> // doctest prints strings with it.

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

using namespace tracker::modules;

namespace {

using Settings = std::vector<std::pair<std::size_t, std::int32_t>>;
using Sound = std::array<std::vector<float>, 2>;

constexpr std::uint32_t frames = 6000;

/// A setting of an operator, from 1 to 5.
constexpr std::size_t of(Fmx::Controller setting, std::size_t op) { return setting + op - 1; }

/// `number` counts from 1, as in a pattern.
Event note(std::uint32_t frame, NoteId id, int number, std::int32_t velocity = 256) {
    Event event;
    event.type = EventType::note_on;
    event.offset = frame;
    event.note = id;
    event.key = number - 1;
    event.value = 30720 - event.key * 256;
    event.velocity = velocity;
    return event;
}
Event off(std::uint32_t frame, NoteId id) {
    Event event;
    event.type = EventType::note_off;
    event.offset = frame;
    event.note = id;
    return event;
}
Event change(std::uint32_t frame, std::uint16_t controller, std::int32_t value) {
    Event event;
    event.type = EventType::controller;
    event.offset = frame;
    event.controller = controller;
    event.value = value;
    return event;
}

/// Operators without envelopes, all silent, and nothing smoothed.
void make_plain(Fmx& module) {
    for (std::size_t op = 1; op <= Fmx::operators; ++op) {
        for (const auto setting :
             {Fmx::op_volume, Fmx::op_attack, Fmx::op_decay, Fmx::op_release}) {
            module.set_controller(of(setting, op), 0);
        }
        module.set_controller(of(Fmx::op_sustain_level, op), 32768);
    }
    module.set_controller(Fmx::volume, 32768);
    module.set_controller(Fmx::smooth, 0);
}

Sound play(const Settings& settings, const std::vector<Event>& events, const Sound* input = nullptr,
           std::uint32_t rate = 44100, std::uint32_t block = frames) {
    Fmx module;
    make_plain(module);
    for (const auto& [number, value] : settings) {
        module.set_controller(number, value);
    }
    module.prepare({.sample_rate = rate, .max_frames = frames, .noise = nullptr});
    const Sound silence{std::vector<float>(frames), std::vector<float>(frames)};
    const auto& in = input != nullptr ? *input : silence;
    Sound sound = silence;
    for (std::uint32_t done = 0; done < frames; done += block) {
        std::vector<Event> now;
        for (auto event : events) {
            if (event.offset >= done && event.offset < done + block) {
                event.offset -= done;
                now.push_back(event);
            }
        }
        const auto channels =
            module.process({.frames = std::min(block, frames - done),
                            .inputs = {in[0].data() + done, in[1].data() + done},
                            .outputs = {sound[0].data() + done, sound[1].data() + done},
                            .events = now});
        if (channels == 0) {
            for (auto& channel : sound) {
                std::fill_n(channel.begin() + done, std::min(block, frames - done), 0.0F);
            }
        }
    }
    return sound;
}

using Figures = std::array<double, 8>;
constexpr std::array<std::size_t, 8> places{5, 40, 300, 1100, 2500, 3500, 4500, 5900};

void compare(const std::vector<float>& sound, const Figures& expected, std::size_t delay = 0) {
    for (std::size_t i = 0; i < places.size(); ++i) {
        INFO("frame ", places[i]);
        CHECK(std::fabs(double{sound[places[i] + delay]} - expected[i]) < 5.0e-5);
    }
}

/// A tone with two harmonics on the left, and noise that must not count on the right.
Sound two_tones() {
    Sound input{std::vector<float>(frames), std::vector<float>(frames)};
    for (std::size_t i = 0; i < frames; ++i) {
        const double t = 2.0 * std::numbers::pi * static_cast<double>(i);
        input[0][i] = static_cast<float>(0.4 * std::sin(t / 147.0) + 0.2 * std::sin(t / 49.0 + 1));
        input[1][i] = i % 3 == 0 ? 0.7F : -0.2F;
    }
    return input;
}

} // namespace

TEST_CASE("the FMX sounds like SunVox's") {
    struct Case {
        std::string name;
        Settings settings;
        std::vector<Event> events;
        Figures left;
        Figures right{}; ///< All 0 if it is the same.
        std::size_t delay = 0;
    };
    const auto n = note(0, 1, 60);
    using F = Fmx;
    const std::vector<Case> cases{
        {"phase modulation",
         {{of(F::op_volume, 4), 9000},
          {of(F::op_volume, 5), 32768},
          {of(F::op_multiplier, 4), 2001}},
         {n},
         {0.994610, 0.982562, 0.524422, 0.652369, -0.566269, 0.690752, 0.416878, 0.704049}},
        {"waveforms, multiplier, phase and constant pitch",
         {{of(F::op_volume, 4), 8000},
          {of(F::op_volume, 5), 30000},
          {of(F::op_wave, 4), 3},
          {of(F::op_wave, 5), 1},
          {of(F::op_multiplier, 5), 1500},
          {of(F::op_phase, 5), 5000},
          {of(F::op_constant_pitch, 4), 9000},
          {of(F::op_output, 4), 3}},
         {note(0, 1, 52, 198)},
         {0.587453, -0.234897, 0.339401, -0.687596, -0.171412, -0.023831, -0.127543, 0.263698}},
        {"self-modulation and feedback",
         {{of(F::op_volume, 4), 20000},
          {of(F::op_volume, 5), 32768},
          {of(F::op_self_modulation, 4), 3000},
          {of(F::op_feedback, 5), 4000},
          {of(F::op_feedback, 4), 2500},
          {of(F::op_multiplier, 4), 3000}},
         {note(0, 1, 48)},
         {-0.508150, 0.504441, 0.909353, -0.361362, -0.940101, -0.371131, -0.280189, -0.896553}},
        {"frequency modulation in a chain",
         {{of(F::op_volume, 3), 20000},
          {of(F::op_volume, 4), 20000},
          {of(F::op_volume, 5), 20000},
          {of(F::op_modulation, 4), 1},
          {of(F::op_modulation, 5), 1},
          {of(F::op_output, 3), 2},
          {of(F::op_output, 4), 2}},
         {note(0, 1, 55)},
         {0.178604, -0.429301, -0.351399, 0.444214, -0.143604, -0.414591, -0.163693, -0.548315}},
        {"amplitude and addition",
         {{of(F::op_volume, 3), 20000},
          {of(F::op_volume, 4), 20000},
          {of(F::op_volume, 5), 20000},
          {of(F::op_modulation, 4), 2},
          {of(F::op_modulation, 5), 3},
          {of(F::op_multiplier, 3), 500},
          {of(F::op_output, 3), 4},
          {of(F::op_output, 4), 2}},
         {note(0, 1, 55)},
         {0.166606, 0.694793, -0.074781, 0.457151, -0.191732, 0.359068, -0.420866, 0.127269}},
        {"minimum and XOR",
         {{of(F::op_volume, 3), 20000},
          {of(F::op_volume, 4), 20000},
          {of(F::op_volume, 5), 20000},
          {of(F::op_modulation, 4), 5},
          {of(F::op_modulation, 5), 8},
          {of(F::op_multiplier, 3), 700},
          {of(F::op_output, 3), 4},
          {of(F::op_output, 4), 2}},
         {note(0, 1, 55)},
         {0.200029, 0.311825, 0.176299, 0.535790, 0.072382, -0.490509, 0.232160, -0.252016}},
        {"smaller amplitude and phase+",
         {{of(F::op_volume, 3), 20000},
          {of(F::op_volume, 4), 20000},
          {of(F::op_volume, 5), 20000},
          {of(F::op_modulation, 4), 10},
          {of(F::op_modulation, 5), 9},
          {of(F::op_feedback, 5), 3000},
          {of(F::op_multiplier, 3), 700},
          {of(F::op_output, 3), 4},
          {of(F::op_output, 4), 2}},
         {note(0, 1, 55)},
         {0.488058, -0.516092, 0.130770, 0.451870, -0.598809, 0.570254, -0.351106, -0.335089}},
        {"envelopes and scalings",
         {{of(F::op_volume, 4), 12000},
          {of(F::op_volume, 5), 32768},
          {of(F::op_attack, 4), 20},
          {of(F::op_decay, 4), 30},
          {of(F::op_sustain_level, 4), 9000},
          {of(F::op_release, 4), 25},
          {of(F::op_attack, 5), 5},
          {of(F::op_decay, 5), 60},
          {of(F::op_sustain_level, 5), 20000},
          {of(F::op_release, 5), 30},
          {of(F::op_attack_curve, 5), 2},
          {of(F::op_decay_curve, 5), 1},
          {of(F::op_envelope_scaling, 5), 170},
          {of(F::op_volume_scaling, 5), 100},
          {of(F::op_velocity, 5), 200},
          {of(F::op_velocity, 4), 90},
          {F::envelope_gain, 1500}},
         {note(0, 1, 64, 192), off(3000, 1)},
         {0.0, -0.009635, 0.419948, 0.007938, 0.310583, 0.013153, 0.0, 0.0}},
        {"a voice that is taken over",
         {{of(F::op_volume, 5), 32768},
          {of(F::op_attack, 5), 10},
          {of(F::op_release, 5), 20},
          {F::smooth, 2},
          {F::polyphony, 1}},
         {n, note(1090, 2, 67, 118), off(3300, 2)},
         {0.004675, 0.030119, 0.536362, 0.896637, -0.343698, 0.217048, 0.0, 0.0}},
        {"changes of panning and volume",
         {{of(F::op_volume, 5), 32768}, {F::channels, 1}, {F::panning, 180}},
         {n, change(1000, F::panning, 40), note(3000, 2, 64, 158)},
         {0.204391, 0.192380, 0.466597, 0.719485, -0.202513, 1.006616, 1.319933, -0.415040},
         {0.344237, 0.324008, 0.785848, 0.665500, -0.063285, 0.314567, 0.412479, -0.129700}},
        // Ours is two frames of the voices later.
        {"a lower sample rate",
         {{of(F::op_volume, 4), 5000}, {of(F::op_volume, 5), 32768}, {F::rate, 3}},
         {n, off(2000, 1), note(3000, 2, 50, 178)},
         {0.629752, 0.019348, 0.150121, 0.314729, 0.0, 0.683488, 0.129543, 0.646372},
         {},
         4},
    };
    for (const auto& [name, settings, events, left, right, delay] : cases) {
        CAPTURE(name);
        const auto sound = play(settings, events);
        compare(sound[0], left, delay);
        compare(sound[1], right == Figures{} ? left : right, delay);
    }
}

TEST_CASE("an FMX takes its input as modulation or as a waveform") {
    const auto input = two_tones();
    const auto modulated =
        play({{of(Fmx::op_volume, 5), 32768}, {Fmx::input_operator, 5}}, {note(0, 1, 60)}, &input);
    compare(modulated[0],
            {0.84337, -0.922795, -0.822181, 0.985332, 0.86185, -0.897872, 0.465794, 0.985716});

    const Settings wave{{of(Fmx::op_volume, 5), 32768}, {of(Fmx::op_wave, 5), 0}};
    const std::vector<Event> events{note(0, 1, 43), change(1000, Fmx::input_wave, 1)};
    const auto captured = play(wave, events, &input);
    compare(captured[0], {0.0, 0.0, 0.0, 0.0, 0.2365, -0.456928, 0.481967, 0.023661});
    // Once it has the waveform, the input doesn't matter, unless it goes on.
    auto changed = input;
    std::fill(changed[0].begin() + 2500, changed[0].end(), 0.0F);
    CHECK(play(wave, events, &changed) == captured);
    const std::vector<Event> always{note(0, 1, 43), change(1000, Fmx::input_wave, 2)};
    CHECK(play(wave, always, &changed)[0].back() == 0.0F);
    CHECK(play(wave, always, &input)[0].back() != 0.0F);
}

TEST_CASE("the noise of an FMX gets duller with its filter") {
    const auto roughness = [](std::int32_t filter) {
        const auto sound = play({{of(Fmx::op_volume, 5), 32768},
                                 {of(Fmx::op_wave, 5), 0},
                                 {of(Fmx::op_noise, 5), 32768},
                                 {Fmx::noise_filter, filter}},
                                {note(0, 1, 60)});
        double steps = 0.0;
        double power = 0.0;
        for (std::size_t i = 1; i < frames; ++i) {
            const double step = double{sound[0][i]} - double{sound[0][i - 1]};
            steps += step * step;
            power += double{sound[0][i]} * double{sound[0][i]};
        }
        CHECK(power / frames > 0.15);
        CHECK(power / frames < 0.45);
        return steps / power;
    };
    CHECK(roughness(32768) > 1.8); // White noise has 2.
    CHECK(roughness(16000) < 0.5);
    CHECK(roughness(4000) < 0.01);
}

TEST_CASE("an FMX with a lower sample rate doesn't depend on the block size") {
    const auto input = two_tones();
    const std::vector<Event> events{
        note(0, 1, 60), note(777, 2, 67),           change(1500, Fmx::rate, 1),
        off(2222, 1),   change(3000, Fmx::rate, 6), off(3500, 2)};
    const Settings settings{{of(Fmx::op_volume, 4), 9000},
                            {of(Fmx::op_volume, 5), 20000},
                            {of(Fmx::op_noise, 5), 1000},
                            {Fmx::input_operator, 4},
                            {Fmx::input_wave, 2},
                            {of(Fmx::op_wave, 4), 0},
                            {Fmx::rate, 2},
                            {Fmx::noise_filter, 9000}};
    for (const std::uint32_t rate : {44100U, 48000U, 96000U, 8000U}) {
        INFO(rate);
        const auto whole = play(settings, events, &input, rate);
        CHECK(play(settings, events, &input, rate, 1) == whole);
        CHECK(play(settings, events, &input, rate, 333) == whole);
        CHECK(std::ranges::all_of(whole[0], [](float x) { return std::fabs(x) < 4.0F; }));
    }
}

TEST_CASE("an FMX checks its custom waveform") {
    const auto issues = [](std::size_t size) {
        const std::vector<std::byte> bytes(size);
        const std::vector<DataBlock> blocks{{0, bytes}};
        std::vector<std::string> found;
        Fmx module;
        module.load_data(blocks, found);
        return found.size();
    };
    CHECK(issues(1024) == 0);
    CHECK(issues(1023) == 1);

    // Values that aren't sound count as 0.
    std::vector<std::byte> bytes;
    const std::array strange{std::numeric_limits<float>::quiet_NaN(),
                             std::numeric_limits<float>::infinity(), 1.0e30F, 0.5F};
    for (std::size_t i = 0; i < Fmx::wave_size; ++i) {
        const auto value = std::bit_cast<std::uint32_t>(strange[i % strange.size()]);
        for (unsigned shift = 0; shift < 32; shift += 8) {
            bytes.push_back(static_cast<std::byte>(value >> shift & 0xFFU));
        }
    }
    Fmx module;
    make_plain(module);
    const std::vector<DataBlock> blocks{{0, bytes}};
    std::vector<std::string> found;
    module.load_data(blocks, found);
    CHECK(found.empty());
    module.set_controller(of(Fmx::op_volume, 5), 32768);
    module.set_controller(of(Fmx::op_wave, 5), 0);
    module.prepare({.sample_rate = 44100, .max_frames = frames, .noise = nullptr});
    std::vector<float> left(frames);
    std::vector<float> right(frames);
    const std::vector<Event> events{note(0, 1, 40)};
    CHECK(module.process(
              {.frames = frames, .outputs = {left.data(), right.data()}, .events = events}) == 2);
    CHECK(std::ranges::max(left) > 0.4F);
    CHECK(std::ranges::all_of(left, [](float x) { return x >= 0.0F && x <= 0.5F; }));
}

TEST_CASE("an offset sets the phase of all operators of an FMX") {
    Settings loud;
    auto moved = loud;
    for (std::size_t op = 1; op <= Fmx::operators; ++op) {
        loud.emplace_back(of(Fmx::op_volume, op), 8000);
        moved.emplace_back(of(Fmx::op_volume, op), 8000);
        moved.emplace_back(of(Fmx::op_phase, op), 0x2345);
    }
    const Event start{.type = EventType::note_on,
                      .value = pitch_base - 48 * 256,
                      .velocity = max_velocity,
                      .note = 1};
    const Event offset{.type = EventType::relative_offset, .value = 0x2345, .note = 1};
    const auto expected = play(moved, {start})[0];
    CHECK(std::ranges::any_of(expected, [](float value) { return std::fabs(value) > 0.1F; }));
    CHECK((expected != play(loud, {start})[0]));
    CHECK((play(loud, {start, offset})[0] == expected));
}
