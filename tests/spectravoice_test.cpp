// The SpectraVoice against SunVox 2.1.4d, whose figures these are; docs/spectravoice.md says how
// they were measured.

#include "engine/module_factory.h"
#include "formats/sunvox_import.h"
#include "modules/spectravoice.h"
#include "tests/sunvox_builder.h"

#include <doctest/doctest.h>

#include <ostream> // doctest prints strings with it.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using namespace tracker::modules;

namespace {

using Settings = std::vector<std::pair<std::size_t, std::int32_t>>;
using Harmonics = std::vector<SpectraVoice::Harmonic>;

/// Loud, at once, without interpolation.
const Settings plain{{SpectraVoice::volume, 256},
                     {SpectraVoice::attack, 0},
                     {SpectraVoice::release, 0},
                     {SpectraVoice::mode, SpectraVoice::nearest}};

Event note(std::uint32_t frame, NoteId id, int pitch) {
    Event event;
    event.type = EventType::note_on;
    event.offset = frame;
    event.note = id;
    event.value = 30720 - pitch * 256;
    event.velocity = 256;
    return event;
}

void set(SpectraVoice& module, const Settings& settings) {
    for (const auto& [number, value] : settings) {
        module.set_controller(number, value);
    }
}

void load(SpectraVoice& module, const Harmonics& harmonics) {
    std::array<std::vector<std::byte>, 4> bytes{
        std::vector<std::byte>(32), std::vector<std::byte>(16), std::vector<std::byte>(16),
        std::vector<std::byte>(16)};
    for (std::size_t i = 0; i < harmonics.size(); ++i) {
        const auto& item = harmonics[i];
        bytes[0][i * 2] = static_cast<std::byte>(item.frequency & 255);
        bytes[0][i * 2 + 1] = static_cast<std::byte>(item.frequency >> 8);
        bytes[1][i] = static_cast<std::byte>(item.volume);
        bytes[2][i] = static_cast<std::byte>(item.width);
        bytes[3][i] = static_cast<std::byte>(item.shape);
    }
    const std::array<DataBlock, 4> blocks{DataBlock{0, bytes[0]}, DataBlock{1, bytes[1]},
                                          DataBlock{2, bytes[2]}, DataBlock{3, bytes[3]}};
    std::vector<std::string> issues;
    module.load_data(blocks, issues);
    CHECK(issues.empty());
}

/// The left channel, in units of 16 bits.
std::vector<float> play(SpectraVoice& module, std::uint32_t frames,
                        const std::vector<Event>& events) {
    module.prepare(
        {.sample_rate = 44100, .max_frames = frames, .smoothing_frames = 0, .noise = nullptr});
    std::vector<float> left(frames);
    std::vector<float> right(frames);
    static_cast<void>(module.process(
        {.frames = frames, .outputs = {left.data(), right.data()}, .events = events}));
    std::ranges::transform(left, left.begin(), [](float value) { return value * 32768.0F; });
    return left;
}

} // namespace

TEST_CASE("the SpectraVoice's later harmonics sound like SunVox's") {
    struct Case {
        Harmonics harmonics;
        std::int32_t resolution;
        std::array<int, 6> values;
    };
    const std::vector<Case> cases{
        {{{3000, 255, 100, 7}}, 0, {-18371, -14694, -7750, 8823, -25758, 1000}},
        {{{3000, 255, 100, 8}}, 0, {4547, 8715, -9599, -26424, 2780, 6811}},
        {{{3000, 255, 100, 9}}, 0, {3733, 5682, -16277, -27739, 3287, -5386}},
        {{{3000, 255, 100, 10}}, 0, {-1319, -7428, -1393, -22859, -782, -13538}},
        {{{3000, 255, 100, 11}}, 0, {1113, -1810, -2543, -30410, 1534, -10163}},
        {{{3000, 255, 100, 12}}, 0, {1968, 575, -4166, -31257, 2434, -8381}},
        {{{3000, 255, 100, 13}}, 0, {3339, 4123, -10664, -29798, 3390, -6335}},
        {{{3000, 255, 100, 14}}, 0, {15138, 807, -3951, -8737, -6393, -9262}},
        {{{3000, 255, 100, 15}}, 0, {6688, 5564, -17594, -32278, -3902, -2839}},
        {{{3000, 255, 100, 16}}, 0, {5059, 8277, -21399, -15682, -693, -2321}},
        {{{3000, 255, 100, 17}}, 0, {2965, 4465, -17806, -28347, 3471, -4638}},
        {{{3000, 255, 100, 18}}, 0, {-9414, 10581, 2817, -517, 6626, 6836}},
        {{{3000, 255, 100, 18}}, 3, {-1780, -3849, -7032, 3781, -16253, -7779}},
        {{{1098, 200, 20, 14}}, 5, {-702, -12069, 2693, 1005, 9332, -2329}},
        {{{400, 200, 60, 1}, {3000, 0, 9, 9}, {3000, 200, 60, 18}, {90, 150, 200, 8}},
         1,
         {3363, -4218, -12350, -19748, -3759, -1140}},
        {{{44, 153, 163, 0}}, 2, {20782, -1784, 9523, -18160, 6571, -3898}},
    };
    constexpr std::array<std::size_t, 6> frames{50, 700, 1500, 2600, 4000, 5300};
    for (const auto& item : cases) {
        CAPTURE(item.harmonics.front().shape);
        CAPTURE(item.resolution);
        SpectraVoice module;
        set(module, plain);
        module.set_controller(SpectraVoice::resolution, item.resolution);
        load(module, item.harmonics);
        const auto sound = play(module, 5400, {note(0, 1, 72)});
        for (std::size_t i = 0; i < frames.size(); ++i) {
            // Rounding of the Fourier transform adds up in long waves.
            CHECK(std::abs(sound[frames[i]] - static_cast<float>(item.values[i])) <=
                  (item.resolution < 3 ? 2.0F : 9.0F));
        }
    }
}

TEST_CASE("the spectrum of a SpectraVoice shows what it plays") {
    constexpr std::uint32_t size = 4096;
    const auto level_at = [](const std::vector<std::int32_t>& levels, std::int32_t frequency) {
        const auto place = static_cast<std::ptrdiff_t>(frequency) * size / 44100;
        return *std::max_element(levels.begin() + place - 2, levels.begin() + place + 3);
    };
    // Overtones get quieter: 80, 60, 50 or 25 percent of the last one.
    constexpr std::array<double, 4> parts{0.8, 0.6, 0.5, 0.25};
    for (std::size_t i = 0; i < parts.size(); ++i) {
        for (const auto first : {SpectraVoice::overtones1, SpectraVoice::wide_overtones1}) {
            const Harmonics one{{2000, 255, 60, first + static_cast<std::int32_t>(i)}};
            const auto levels = SpectraVoice::spectrum(one, size);
            CHECK(level_at(levels, 4000) == doctest::Approx(247 * parts[i]).epsilon(0.05));
            CHECK(std::abs(level_at(levels, 6000) - 247 * parts[i] * parts[i]) < 5);
        }
    }
    // The lines of metal depend on the width and on the number of the harmonic.
    const auto metal = [&](std::int32_t width, std::size_t number) {
        Harmonics harmonics(number);
        harmonics.push_back({3000, 255, width, SpectraVoice::metal_shape});
        return SpectraVoice::spectrum(harmonics, size);
    };
    CHECK(metal(60, 0) == metal(60, 0));
    CHECK(metal(60, 0) != metal(61, 0));
    CHECK(metal(60, 1) == metal(61, 0));
    const auto lines = std::ranges::count_if(metal(60, 0), [](auto level) { return level > 0; });
    CHECK(lines > 50);
    CHECK(lines < 120);
}

TEST_CASE("a SpectraVoice's envelope takes as long as it says, except in old songs") {
    // A square wave without a gap would be loud at once, so look at when it reaches the top.
    const auto level_after = [](std::int32_t old, std::uint32_t frames) {
        SpectraVoice module;
        set(module, plain);
        module.set_controller(SpectraVoice::attack, 5); // 861 frames.
        module.set_controller(SpectraVoice::old_times, old);
        load(module, {{4000, 255, 40, SpectraVoice::square_shape}});
        const auto rising = play(module, frames, {note(0, 1, 72)});
        module.set_controller(SpectraVoice::attack, 0);
        const auto full = play(module, frames, {note(0, 1, 72)});
        const auto sum = [](const std::vector<float>& sound) {
            float result = 0.0F;
            for (std::size_t i = sound.size() - 100; i < sound.size(); ++i) {
                result += std::abs(sound[i]);
            }
            return result;
        };
        return sum(rising) / sum(full);
    };
    CHECK(level_after(0, 480) == doctest::Approx(0.5).epsilon(0.05));
    CHECK(level_after(0, 1000) == doctest::Approx(1.0).epsilon(0.01));
    CHECK(level_after(1, 480) == doctest::Approx(1.0).epsilon(0.01));
}

TEST_CASE("the SpectraVoices of old songs get their options") {
    const auto options = [](std::int32_t version) {
        const auto song = tracker::formats::import_sunvox(tracker::tests::SunvoxBuilder()
                                                              .chunk("SVOX")
                                                              .values("BVER", {version})
                                                              .values("SFFF", {8})
                                                              .text("STYP", "SpectraVoice")
                                                              .chunk("SEND")
                                                              .file());
        REQUIRE(song.value);
        const auto& module = *song.value->modules.at(0);
        std::vector<std::int32_t> values;
        for (std::size_t i = SpectraVoice::old_times; i < SpectraVoice::controller_count; ++i) {
            values.push_back(
                tracker::engine::stored_value(module, SpectraVoice::controller_info[i]));
        }
        return values;
    };
    using Values = std::vector<std::int32_t>;
    CHECK(options(0x103) == Values{1, 1, 1});
    CHECK(options(0x01000000) == Values{1, 1, 0});
    CHECK(options(0x010905FF) == Values{1, 1, 0});
    CHECK(options(0x01090600) == Values{0, 1, 0});
    CHECK(options(0x02010300) == Values{0, 1, 0});
    CHECK(options(0x02010301) == Values{0, 0, 0});
}
