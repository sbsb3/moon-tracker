#pragma once

#include "tests/song_writer.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace tracker::tests {

inline std::vector<std::byte> counting_bytes(std::size_t size) {
    std::vector<std::byte> bytes(size);
    for (std::size_t i = 0; i < size; ++i) {
        bytes[i] = static_cast<std::byte>(i & 0xFFU);
    }
    return bytes;
}

/// The project in tests/data/project-v1.tracker, which uses everything in version 1 of the format.
/// Once version 1 is released, never change it: files of every version must keep their meaning.
inline core::Project project_v1() {
    core::Project project;
    project.name = "Ex\u00E4mple \"1\"\n";
    project.version = 0x02010400;
    project.base_version = 0x01090000;
    project.bpm = 140;
    project.ticks_per_line = 3;
    project.whole_tick_delays = true;
    project.restart_line = 16;
    project.global_volume = 90;
    project.grid_beat = 3;
    project.grid_bar = 0;
    project.sync = 0x1E;
    project.flags = 0x80000001;
    project.foreign = {{{'T', 'G', 'R', 'D'}, counting_bytes(4)},
                       {{'\0', '\xFF', '"', ' '}, counting_bytes(65)}};
    project.foreign_members = {{"future", R"({"a": [1.50, true, null], "b": "\u00e4"})"}};
    project.foreign_files = {{"modules/2/0.bin", counting_bytes(3)}, {"notes.txt", {}}};

    auto pattern = make_pattern(2, 3);
    pattern.name = "\xC0 not UTF-8";
    pattern.height = 32;
    pattern.appearance = 1;
    pattern.icon.emplace()[3] = std::byte{0xA5};
    pattern.foreground = {1, 2, 3};
    pattern.background = {250, 251, 252};
    tests::cell(pattern, 0, 0) = {61, 129, 3, 2, 1, 0x1234};
    tests::cell(pattern, 1, 1) = {128, 0, 0x0102, 255, 255, 0xFFFF};
    place(project, pattern, -4);
    project.patterns.back().y = 8;
    project.patterns.emplace_back(); // An empty slot.
    place_clone(project, 0, 16);
    project.patterns.back().foreign = {{{'P', 'X', 'Y', 'Z'}, {}}};
    project.patterns.back().foreign_members = {{"future", "-1e5"}};
    pattern.events.erase(pattern.events.begin() + 3, pattern.events.end()); // As if damaged.
    pattern.icon.reset();
    place(project, pattern, 20);
    project.patterns.emplace_back().x = 7; // A position without a pattern.

    project.modules.emplace_back(make_output({2, core::Module::no_link, 3}));
    project.modules.back()->input_ports = {1, core::Module::no_link};
    project.modules.back()->input_targets = {0, 0, 255};
    project.modules.emplace_back();
    auto sampler = make_synth("Sampler", {128, -1, 0x8000});
    sampler.finetune = -20;
    sampler.relative_note = 12;
    sampler.x = 100;
    sampler.y = -200;
    sampler.layer = 1;
    sampler.scale = 300;
    sampler.color = core::Color{7, 8, 9};
    sampler.picture = core::ModulePicture::mirrored_bars;
    sampler.midi_controls = {{3, 0, 74, 0x8000, 0}, {1, 16, 119, 0, 0x4000}};
    sampler.midi_notes = {core::MidiNotes::When::always, 16};
    sampler.midi_output = {"Synth \"\xC0\"", 16, 16383, 0};
    sampler.data_slots = 16;
    sampler.data = {{0, counting_bytes(64), std::nullopt, std::nullopt},
                    {1, counting_bytes(300), 1U, 22050U},
                    {1, {}, 0U, 0xFFFFFFFFU}};
    sampler.foreign = {{{'S', 'M', 'I', 'I'}, counting_bytes(4)}};
    project.modules.emplace_back(sampler);
    auto unknown = make_effect("Not \xFF yet", {1, 2}, {2});
    unknown.midi_notes.when = core::MidiNotes::When::never;
    unknown.foreign_members = {{"state", "[]"}};
    unknown.data = {{7, counting_bytes(1000), std::nullopt, std::nullopt}};
    project.modules.emplace_back(unknown);
    return project;
}

} // namespace tracker::tests
