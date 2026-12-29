#include "io/audio_device.h"
#include "io/midi_input.h"
#include "io/midi_output.h"

#include <doctest/doctest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <ostream> // doctest prints strings with it.
#include <string>
#include <thread>
#include <vector>

using namespace tracker;

TEST_CASE("a simulated audio device asks for sound") {
    for (const bool record : {false, true}) {
        CAPTURE(record);
        std::atomic<std::size_t> frames{0};
        std::atomic<bool> valid{true};
        io::AudioConfig config;
        config.record = record;
        config.simulate = true;
        io::AudioDevice device;
        const auto error = device.open(config, [&](const io::AudioBlock& block) {
            valid = valid && block.left.size() == block.right.size() &&
                    block.input_left.size() == (record ? block.left.size() : 0) &&
                    block.input_right.size() == block.input_left.size();
            frames += block.left.size();
        });
        REQUIRE(error.empty());
        CHECK(device.running());
        CHECK(device.buffered() > 0.0);
        CHECK_FALSE(device.output_name().empty());
        CHECK(device.recording() == record);
        CHECK(device.input_name().empty() != record);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (frames < 4800 && std::chrono::steady_clock::now() < deadline) {
            CHECK_FALSE(device.poll());
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        CHECK(frames >= 4800);
        CHECK(valid);
        CHECK(device.longest_gap() > 0.0);
        device.close();
        CHECK_FALSE(device.running());
        const std::size_t after = frames;
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        CHECK(frames == after);
    }
}

TEST_CASE("a simulated device stands in for one that is missing") {
    io::AudioConfig config;
    config.output = "No device has this name";
    config.simulate = true;
    io::AudioDevice device;
    const auto error = device.open(config, [](const io::AudioBlock&) {});
    CHECK(error.empty());
    CHECK(device.running());
    CHECK_FALSE(device.poll());
}

TEST_CASE("drivers for sound can be chosen") {
    const auto drivers = io::AudioDevice::drivers();
    CHECK_FALSE(drivers.empty());
    for (const auto& name : drivers) {
        CHECK_FALSE(name.empty());
        CHECK(name != "Null"); // Only for tests.
    }
    io::AudioConfig config;
    config.driver = "No driver has this name";
    config.sample_rate = 96000;
    config.simulate = true;
    io::AudioDevice device;
    CHECK(device.driver().empty());
    CHECK(device.device_rate() == 0);
    REQUIRE(device.open(config, [](const io::AudioBlock&) {}).empty());
    CHECK(device.driver() == "Null");
    CHECK(device.device_rate() == 96000);
}

TEST_CASE("MIDI input copes with systems without ports") {
    static_cast<void>(io::MidiInput::names());
    io::MidiInput input;
    CHECK_FALSE(input.poll());
    input.open([](const std::string&) { return false; },
               [](const std::string&, std::span<const std::uint8_t>) {});
    CHECK(input.open_ports().empty());
    CHECK_FALSE(input.poll());
}

TEST_CASE("the numbers of MIDI ports aren't part of their names") {
    const auto name = [](const char* text) { return io::MidiInput::without_number(text); };
    CHECK(name("Keys 0") == "Keys");                  // Windows.
    CHECK(name("Keys 2 13") == "Keys 2");             // Only the last one.
    CHECK(name("Keys:Port 1 20:0") == "Keys:Port 1"); // Linux.
    CHECK(name("Keys") == "Keys");
    CHECK(name("MK49") == "MK49");
    CHECK(name("Keys ") == "Keys ");
    CHECK(name("12") == "12");
    CHECK(name(" 1") == " 1");
    CHECK(name("") == "");
}

TEST_CASE("MIDI messages wait for their time and keep their order") {
    io::MidiSchedule schedule;
    const auto message = [](std::int64_t time, std::uint8_t key) {
        return io::TimedMidi{1, {0x90, key, 100}, 3, time};
    };
    schedule.add(message(20, 1));
    schedule.add(message(10, 2));
    schedule.add(message(20, 3));
    CHECK_FALSE(schedule.take(9));
    std::vector<int> keys;
    while (const auto next = schedule.take(20)) {
        keys.push_back(next->bytes[1]);
    }
    CHECK(keys == std::vector<int>{2, 1, 3});
    schedule.add(message(5, 4));
    schedule.clear();
    CHECK_FALSE(schedule.take(100));
}

TEST_CASE("keys that a MIDI device holds are let go") {
    using Message = std::array<std::uint8_t, 3>;
    io::HeldKeys held;
    held.follow(Message{0x90, 60, 100});
    held.follow(Message{0x9F, 127, 1});
    held.follow(Message{0x91, 61, 100});
    held.follow(Message{0x81, 61, 0});
    held.follow(Message{0x92, 62, 100});
    held.follow(Message{0x92, 62, 0});     // Ends the note too.
    held.follow(Message{0xB0, 64, 127});   // Not a key.
    held.follow(Message{0x90, 0xFF, 127}); // Damaged.
    std::vector<Message> sent;
    held.release([&](const Message& message) { sent.push_back(message); });
    CHECK((sent == std::vector<Message>{{0x80, 60, 64}, {0x8F, 127, 64}}));
    sent.clear();
    held.release([&](const Message& message) { sent.push_back(message); });
    CHECK(sent.empty());
}

TEST_CASE("MIDI output takes its messages without any port") {
    static_cast<void>(io::MidiOutput::names());
    io::MidiOutput output;
    CHECK_FALSE(output.poll());
    output.want({12345}); // Nothing has this ID.
    std::atomic<int> asked{0};
    output.open([](const std::string&) { return std::uint64_t{1}; },
                [&](io::TimedMidi& message) {
                    message = {12345, {0x90, 60, 100}, 3, 0};
                    return ++asked % 2 == 0;
                });
    CHECK(output.open_ports().empty());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (asked < 10 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(asked >= 10);
    output.close();
    const int after = asked;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(asked == after);
}
