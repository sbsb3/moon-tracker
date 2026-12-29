#include "engine/engine.h"
#include "engine/midi_sender.h"
#include "engine/player.h"
#include "tests/playback_songs.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <ostream> // doctest prints strings with it.
#include <span>
#include <string>
#include <vector>

using namespace tracker;
using namespace tracker::tests;
using engine::MidiSender;
using engine::OutgoingMidi;
using engine::Player;

namespace {

constexpr std::uint32_t rate = 48000;
constexpr std::size_t tick = 960; ///< Of 125 BPM.
constexpr std::int64_t second = 1'000'000'000;

struct Sent {
    std::int64_t frame = 0;
    std::vector<int> bytes;

    bool operator==(const Sent&) const = default;
};
std::ostream& operator<<(std::ostream& out, const Sent& sent) {
    out << sent.frame << ":";
    for (const int byte : sent.bytes) {
        out << ' ' << byte;
    }
    return out;
}
using Messages = std::vector<Sent>;
std::ostream& operator<<(std::ostream& out, const Messages& messages) {
    for (const auto& sent : messages) {
        out << sent << "; ";
    }
    return out;
}

std::shared_ptr<const core::Project> shared(core::Project song) {
    return std::make_shared<const core::Project>(std::move(song));
}

/// Renders with exact times and collects what is sent.
class Device {
public:
    explicit Device(const core::Project& song) : player_(shared(song), {.sample_rate = rate}) {}

    [[nodiscard]] Player& player() noexcept { return player_; }

    Messages render(std::size_t frames, std::size_t block = 480) {
        Messages messages;
        std::vector<float> left(block);
        std::vector<float> right(block);
        while (frames > 0) {
            const auto count = std::min(block, frames);
            player_.render(std::span(left).first(count), std::span(right).first(count),
                           second + static_cast<std::int64_t>(done_) * second / rate);
            done_ += count;
            frames -= count;
            for (OutgoingMidi next; player_.next_midi(next);) {
                const auto& message = next.message;
                ports.push_back(next.port);
                messages.push_back(
                    {std::llround(static_cast<double>(message.time - second) * rate / second),
                     {message.bytes.begin(), message.bytes.begin() + message.size}});
            }
        }
        return messages;
    }

    std::vector<std::uint64_t> ports;

private:
    Player player_;
    std::size_t done_ = 0;
};

/// A Generator that plays the device "A". Nothing links it to the output.
core::Project song_with(core::Pattern pattern, std::uint8_t channel = 1) {
    auto song = make_song({make_output({}), make_generator()});
    song.modules[1]->midi_output = {"A", channel, -1, -1};
    place(song, std::move(pattern), 0);
    return song;
}

Messages play(const core::Project& song, std::size_t frames, std::size_t block = 480) {
    Device device(song);
    device.player().play();
    return device.render(frames, block);
}

core::NoteEvent control_of(int module, int number, int value) {
    return control(number, value, module);
}

} // namespace

TEST_CASE("ports are known by their names") {
    CHECK(engine::midi_port_id("") == 0);
    CHECK(engine::midi_port_id("A") != 0);
    CHECK(engine::midi_port_id("A") != engine::midi_port_id("B"));
}

TEST_CASE("a module plays the notes that it gets on a MIDI device") {
    auto pattern = make_pattern(1, 4);
    tests::cell(pattern, 0, 0) = note(61, 1);
    tests::cell(pattern, 0, 1) = note(65, 1, 65);
    tests::cell(pattern, 0, 2).note = core::NoteEvent::note_off;
    const auto song = song_with(pattern, 3);
    constexpr std::int64_t line = 6 * tick;
    const Messages expected{{0, {0x92, 60, 127}},
                            {line, {0x82, 60, 64}},
                            {line, {0x92, 64, 63}},
                            {2 * line, {0x82, 64, 64}}};
    for (const std::size_t block : {1U, 7U, 480U, 4096U}) {
        CAPTURE(block);
        CHECK(play(song, 4 * 6 * tick, block) == expected);
    }
    Device device(song);
    device.player().play();
    static_cast<void>(device.render(1000));
    CHECK(device.ports.at(0) == engine::midi_port_id("A"));

    auto none = song;
    none.modules[1]->midi_output = {};
    CHECK(play(none, 4 * 6 * tick).empty());
    auto muted = song;
    muted.modules[1]->flags |= core::Module::flag_mute;
    CHECK(play(muted, 4 * 6 * tick).empty());
}

TEST_CASE("delayed notes reach a MIDI device within the tick") {
    auto pattern = make_pattern(1, 1);
    tests::cell(pattern, 0, 0) = note(61, 1);
    tests::cell(pattern, 0, 0).effect = 0x41; // 1/32 of a line.
    const auto messages = play(song_with(pattern), 2000, 512);
    REQUIRE(messages.size() == 1);
    CHECK(messages[0].frame == 180);
}

TEST_CASE("controllers from 80 on change those of the device") {
    auto pattern = make_pattern(4, 1);
    tests::cell(pattern, 0, 0) = control_of(1, 0x81, 0x4001);
    tests::cell(pattern, 1, 0) = control_of(1, 0x9F, 0x8000);
    tests::cell(pattern, 2, 0) = control_of(1, 0xA0, 0x4000); // The first with 7 bits.
    tests::cell(pattern, 3, 0) = control_of(1, 0xDB, 0xFFFF);
    CHECK(play(song_with(pattern), 100) == Messages{{0, {0xB0, 1, 64}},
                                                    {0, {0xB0, 33, 0}},
                                                    {0, {0xB0, 31, 127}},
                                                    {0, {0xB0, 63, 127}},
                                                    {0, {0xB0, 32, 64}},
                                                    {0, {0xB0, 91, 127}}});

    auto short_values = make_pattern(2, 1);
    tests::cell(short_values, 0, 0) = effect(0x34, 0x0800);
    tests::cell(short_values, 1, 0) = control_of(1, 0x81, 0x4000);
    CHECK(play(song_with(short_values), 100) == Messages{{0, {0xB0, 1, 64}}});
}

TEST_CASE("effect 35 sends other messages in place of a controller") {
    auto pattern = make_pattern(4, 3);
    const auto bind = [&](std::uint32_t track, int value) {
        auto& event = tests::cell(pattern, track, 0);
        event = effect(0x35, value);
        event.module = 2;
    };
    bind(0, 0x0081);
    bind(1, 0x0182);
    bind(2, 0x0283);
    bind(3, 0x0384); // There is no such message.
    for (std::uint32_t track = 0; track < 4; ++track) {
        tests::cell(pattern, track, 1) = control_of(1, static_cast<int>(0x81 + track), 0x4001 * 2);
    }
    tests::cell(pattern, 0, 1).value = 0x4000;
    tests::cell(pattern, 1, 1).value = 0x2000;
    tests::cell(pattern, 2, 1).value = 0x4002;
    tests::cell(pattern, 3, 1).value = 0;
    tests::cell(pattern, 0, 2) = effect(0x35, 0x0200);
    tests::cell(pattern, 0, 2).module = 2;
    tests::cell(pattern, 1, 2) = control_of(1, 0x83, 0);
    constexpr std::int64_t line = 6 * tick;
    const Messages expected{{line, {0xC0, 64}},       {line, {0xD0, 32}},
                            {line, {0xE0, 1, 64}},    {line, {0xB0, 4, 0}},
                            {line, {0xB0, 36, 0}},    {2 * line, {0xB0, 3, 0}},
                            {2 * line, {0xB0, 35, 0}}};
    const auto song = song_with(pattern);
    CHECK(play(song, 3 * 6 * tick) == expected);

    // An edit doesn't forget it, but a new start does.
    Device device(song);
    device.player().play();
    static_cast<void>(device.render(1000));
    auto edited = song;
    edited.name = "Other";
    device.player().set_project(shared(edited));
    CHECK(device.render(6 * tick).at(0).bytes == std::vector{0xC0, 64});
    device.player().play(1);
    CHECK(device.render(100).at(0).bytes == std::vector{0xB0, 1, 64});
}

TEST_CASE("bank and program come before the first note") {
    auto song = song_with(make_pattern(1, 1));
    song.modules[1]->midi_output = {"A", 2, 129, 5};
    Device device(song);
    CHECK(device.render(100).empty());
    const auto first = device.player().note_on(1, 60, 256);
    CHECK(device.render(100) ==
          Messages{
              {100, {0xB1, 0, 1}}, {100, {0xB1, 32, 1}}, {100, {0xC1, 5}}, {100, {0x91, 60, 127}}});
    device.player().note_off(1, first);
    device.player().note_on(1, 62, 256);
    CHECK(device.render(100) == Messages{{200, {0x81, 60, 64}}, {200, {0x91, 62, 127}}});
    song.modules[1]->midi_output.program = 6;
    device.player().set_project(shared(song));
    CHECK(device.render(100).empty()); // The note goes on.
    device.player().note_on(1, 64, 256);
    const auto messages = device.render(100);
    REQUIRE(messages.size() == 4);
    CHECK(messages[2].bytes == std::vector{0xC1, 6});
}

TEST_CASE("no note of a MIDI device hangs") {
    const auto song = song_with(make_pattern(1, 1));
    const std::vector ended{0x80, 60, 64};
    Device device(song);
    auto& player = device.player();
    const auto start = [&] {
        player.note_on(1, 60, 256);
        REQUIRE(device.render(100).size() == 1);
    };
    const auto only = [&] {
        const auto messages = device.render(100);
        return messages.size() == 1 && messages[0].bytes == ended;
    };
    start();
    player.silence();
    CHECK(only());

    start();
    auto other = song;
    other.modules[1]->midi_output.channel = 2;
    player.set_project(shared(other));
    CHECK(only());
    player.set_project(shared(song));
    CHECK(device.render(100).empty());

    start();
    other = song;
    other.modules.pop_back();
    player.set_project(shared(other));
    CHECK(only());
    player.set_project(shared(song));
    CHECK(device.render(100).empty());

    // The same key again ends the first note, whose own end then does nothing.
    const auto first = player.note_on(1, 60, 256);
    const auto second_note = player.note_on(1, 60, 256);
    CHECK(device.render(100).size() == 3);
    player.note_off(1, first);
    CHECK(device.render(100).empty());
    player.note_off(1, second_note);
    CHECK(only());

    // More notes than there is room for: the oldest one ends.
    auto many = song;
    for (std::uint8_t channel = 2; channel <= 3; ++channel) {
        many.modules.push_back(many.modules[1]);
        many.modules.back()->midi_output.channel = channel;
    }
    Device crowded(many);
    for (int i = 0; i < 257; ++i) {
        crowded.player().note_on(1 + static_cast<std::uint32_t>(i / 128),
                                 static_cast<std::uint8_t>(i % 128), 256);
    }
    const auto messages = crowded.render(100);
    CHECK(messages.size() == 258);
    CHECK(std::ranges::count_if(messages, [](const Sent& sent) {
              return sent.bytes[0] == 0x80 && sent.bytes[1] == 0;
          }) == 1);
}

TEST_CASE("messages that nobody fetches leave room for the ends of notes") {
    MidiSender sender;
    int accepted = 0;
    while (sender.add(1, {0xB0, 1, 2}, 0)) {
        ++accepted;
    }
    CHECK(accepted > 1000);
    CHECK(sender.add(1, {0x80, 1, 2}, 0, true));
}

TEST_CASE("blocks that come in bursts still send evenly") {
    MidiSender sender;
    constexpr std::uint32_t frames = 240; // 5 ms, but two every 10 ms.
    std::int64_t last = 0;
    std::int64_t largest = 0;
    std::int64_t smallest = second;
    for (std::int64_t block = 0; block < 1000; ++block) {
        sender.begin_block(second + block / 2 * second / 100, frames, rate);
        CHECK(sender.add(1, {0xC0, 1}, 0));
        OutgoingMidi sent;
        REQUIRE(sender.pop(sent));
        if (block > 500) {
            largest = std::max(largest, sent.message.time - last);
            smallest = std::min(smallest, sent.message.time - last);
        }
        last = sent.message.time;
    }
    CHECK(largest < second / 1000 * 11 / 2);
    CHECK(smallest > second / 1000 * 9 / 2);
    // After a gap, the time starts anew.
    sender.begin_block(100 * second, frames, rate);
    CHECK(sender.add(1, {0xC0, 1}, 240));
    OutgoingMidi sent;
    REQUIRE(sender.pop(sent));
    CHECK(sent.message.time == 100 * second + second / 200);
}

TEST_CASE("event modules play MIDI devices") {
    // A MultiSynth, whose notes go a fifth up, into a module with a device.
    auto song =
        make_song({make_output({2}), make_synth("MultiSynth", {128 + 7}), make_generator()});
    song.modules[2]->inputs = {1};
    song.modules[2]->midi_output = {"A", 1, -1, -1};
    auto pattern = make_pattern(1, 2);
    tests::cell(pattern, 0, 0) = note(61, 1);
    tests::cell(pattern, 0, 1).note = core::NoteEvent::note_off;
    place(song, pattern, 0);
    CHECK(play(song, 12 * tick) ==
          Messages{{0, {0x90, 67, 127}}, {6 * std::int64_t{tick}, {0x80, 67, 64}}});

    // Pitch2Ctl moves a controller of the device.
    song.modules[1] = make_synth("Pitch2Ctl", {1, 0, 0, 120, 0, 0x8000, 0x81});
    const auto messages = play(song, 6 * tick);
    REQUIRE(messages.size() == 2);
    CHECK(messages[0].bytes == std::vector{0xB0, 1, 64});
}

TEST_CASE("a song inside a MetaModule can't play MIDI devices") {
    engine::EngineConfig config;
    config.songs = 2;
    const engine::Engine inner(shared(song_with(make_pattern(1, 1))), config);
    CHECK(std::ranges::any_of(inner.issues(), [](const std::string& issue) {
        return issue.find("MIDI output") != std::string::npos;
    }));
}
