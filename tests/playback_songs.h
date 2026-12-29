#pragma once

#include "core/project.h"
#include "tests/instrument_data.h"
#include "tests/metamodule_data.h"
#include "tests/ogg_data.h"
#include "tests/song_writer.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

/// Songs that exercise the engine. They are compared with the archived engine, so they stay
/// within what it supports: 8 tracks, tempo up to 255 BPM, and one input per Generator.
namespace tracker::tests {

/// Automation value for a release of 16. Below 12, a release takes a single step, and the archived
/// engine then plays one more frame than ours, depending on the block size.
inline constexpr int shortest_release = 0x0400;

struct NamedSong {
    std::string name;
    core::Project project;
};

/// Every waveform over a wide pitch range, in stereo and mono, with tuning and panning.
inline core::Project waveform_song() {
    auto tuned = make_generator({200, 0, 40, 0, 0, 8, 0, 1, 0});
    tuned.finetune = 100;
    tuned.relative_note = -5;
    auto song = make_song({make_output({1, 2, 3}), make_generator({128, 0, 128, 0, 0, 8, 0, 1, 0}),
                           tuned, make_generator({256, 0, 200, 0, 0, 8, 1, 1, 0})});
    auto pattern = make_pattern(3, 60);
    for (std::uint32_t line = 0; line < 60; line += 2) {
        const int waveform = static_cast<int>(line / 2 % 5);
        const int pitch = 1 + static_cast<int>(line) * 2;
        for (int track = 0; track < 3; ++track) {
            const auto t = static_cast<std::uint32_t>(track);
            cell(pattern, t, line) =
                note(pitch + track * 3, track + 1, 129 - static_cast<int>(line));
            cell(pattern, t, line).controller = 2;
            cell(pattern, t, line).value = static_cast<std::uint16_t>(waveform);
        }
    }
    place(song, std::move(pattern), 0);
    return song;
}

/// Attack, release and sustain settings, with more notes than voices.
inline core::Project envelope_song() {
    auto song =
        make_song({make_output({1, 2, 3, 4}), make_generator({128, 1, 128, 60, 90, 3, 0, 1}),
                   make_generator({128, 0, 128, 0, 200, 2, 0, 0}),
                   make_generator({128, 2, 128, 100, 0, 1, 0, 0}),
                   make_generator({128, 4, 128, 0, 0, 4, 0, 0})});
    auto pattern = make_pattern(8, 32);
    for (std::uint32_t line = 0; line < 32; ++line) {
        const auto track = line * 3 % 8;
        cell(pattern, track, line) =
            note(40 + static_cast<int>(line * 7 % 24), 1 + static_cast<int>(line % 4));
        if (line % 5 == 4) {
            cell(pattern, (track + 5) % 8, line) = note(core::NoteEvent::note_off, -1);
        }
    }
    place(song, std::move(pattern), 0);
    return song;
}

/// All pattern effects, including the values they remember across patterns.
inline core::Project effect_song() {
    auto song = make_song({make_output({1}), make_generator({128, 0, 128, 0, 30, 8, 0, 1})});
    auto pattern = make_pattern(4, 32);
    cell(pattern, 0, 0) = note(60, 1);
    cell(pattern, 0, 1) = effect(0x01, 0x20);
    cell(pattern, 0, 2) = effect(0x01, 0);
    cell(pattern, 0, 4) = effect(0x02, 0x40);
    cell(pattern, 0, 6) = note(72, 1);
    cell(pattern, 0, 6).effect = 0x03;
    cell(pattern, 0, 6).value = 0x18;
    for (std::uint32_t line = 7; line < 16; ++line) {
        cell(pattern, 0, line) = effect(0x03, 0);
    }
    cell(pattern, 1, 0) = note(48, 1, 100);
    for (std::uint32_t line = 1; line < 8; ++line) {
        cell(pattern, 1, line) = effect(0x08, 0x0407);
    }
    cell(pattern, 1, 10) = effect(0x01, 0x4000 / 8);
    cell(pattern, 1, 12) = note(30, 1);
    cell(pattern, 1, 13) = effect(0x02, 0x1000);
    cell(pattern, 2, 0) = note(55, 1, 20);
    cell(pattern, 2, 2) = effect(0x0A, 0x0800);
    cell(pattern, 2, 3) = effect(0x0A, 0x0800);
    cell(pattern, 2, 6) = effect(0x0A, 0x0003);
    cell(pattern, 2, 7) = effect(0x0A, 0x0203);
    cell(pattern, 2, 9).velocity = 90;
    cell(pattern, 2, 12) = note(67, 1);
    // No 09 here: it sets the phase of a Generator, as in SunVox 2, and the archive ignores it.
    cell(pattern, 3, 5) = effect(0x0F, 3);
    cell(pattern, 3, 11) = effect(0x0F, 200);
    cell(pattern, 3, 20) = effect(0x0F, 0);
    cell(pattern, 3, 25) = effect(0x0F, 7);
    place(song, std::move(pattern), 0);

    auto next = make_pattern(4, 8);
    cell(next, 0, 0) = note(50, 1);
    // With a speed: SunVox 2 forgets the one from the first pattern, unlike the archive.
    cell(next, 0, 1) = effect(0x01, 0x20);
    cell(next, 2, 0) = note(50, 1);
    cell(next, 2, 1) = effect(0x02, 0x10);
    place(song, std::move(next), 32);
    return song;
}

/// Controller changes for the module and for single notes.
inline core::Project controller_song() {
    auto song = make_song({make_output({1, 2}), make_generator({128, 0, 128, 20, 20, 8, 0, 1, 0}),
                           make_generator({128, 1, 100, 0, 0, 8, 0, 1, 0})});
    auto pattern = make_pattern(4, 40);
    cell(pattern, 0, 0) = note(50, 1);
    cell(pattern, 1, 0) = note(57, 1);
    cell(pattern, 2, 0) = note(38, 2);
    cell(pattern, 0, 2) = control(1, 0x2000, 1);
    cell(pattern, 0, 3) = control(1, 0xFFFF, 1);
    cell(pattern, 0, 4) = control(3, 0x1000, 1);
    cell(pattern, 1, 5) = control(3, 0x8000);
    cell(pattern, 1, 6) = control(2, 2);
    cell(pattern, 2, 6) = control(3, 0x6000);
    cell(pattern, 2, 7) = control(2, 3, 2); // Only affects later notes.
    cell(pattern, 2, 9) = note(40, 2);
    cell(pattern, 3, 10) = control(2, 1); // No note on this track.
    cell(pattern, 3, 11) = control(4, 0x8000, 1);
    cell(pattern, 3, 12) = control(5, 0x7000, 1);
    cell(pattern, 3, 13) = control(6, 900, 1);
    cell(pattern, 3, 14) = control(6, 0, 2);
    cell(pattern, 3, 15) = control(7, 1, 2);
    cell(pattern, 3, 16) = control(8, 0, 1);
    cell(pattern, 0, 17) = note(62, 1);
    cell(pattern, 1, 18) = note(65, 1);
    cell(pattern, 2, 19) = note(45, 2);
    cell(pattern, 2, 20) = note(47, 2);
    cell(pattern, 3, 22) = control(40, 0x4000, 1); // There is no such controller.
    cell(pattern, 3, 24) = control(5, shortest_release, 1);
    place(song, std::move(pattern), 0);
    return song;
}

/// Overlapping patterns, clones, gaps, an early start and commands in the note column.
inline core::Project timeline_song() {
    auto song = make_song({make_output({1}), make_generator({128, 1, 128, 0, 100, 16, 0, 1})});
    song.bpm = 140;
    song.ticks_per_line = 5;
    auto first = make_pattern(2, 12);
    cell(first, 0, 0) = note(40, 1);
    cell(first, 1, 5) = note(47, 1);
    cell(first, 0, 9) = note(core::NoteEvent::note_off, -1);
    auto second = make_pattern(1, 6);
    cell(second, 0, 0) = note(64, 1);
    cell(second, 0, 3) = note(66, 1);
    auto commands = make_pattern(1, 6);
    cell(commands, 0, 1).note = 129;
    cell(commands, 0, 4).note = 130;
    place(song, std::move(first), -3);
    place(song, std::move(second), 4);
    place_clone(song, 0, 6);
    place_clone(song, 1, 4);
    song.patterns.emplace_back();
    place(song, std::move(commands), 21);
    place_clone(song, 0, 19);
    place_clone(song, 1, 40);
    return song;
}

/// Frequency modulation, chains, shared sources, and muted modules.
inline core::Project routing_song() {
    auto muted = make_generator({200, 2, 128, 0, 0, 8, 0, 1, 0});
    muted.flags |= core::Module::flag_mute;
    auto song = make_song({make_output({1, -1, 3, 4, 5}),
                           make_generator({128, 0, 128, 0, 60, 8, 0, 1, 256}, {2}),
                           make_generator({256, 0, 60, 0, 0, 8, 0, 1, 0}),
                           make_generator({128, 1, 128, 0, 0, 8, 0, 1, 90}, {2, 6}), muted,
                           make_generator({90, 4, 90, 10, 0, 8, 1, 1, 40}, {1}),
                           make_generator({256, 2, 128, 0, 0, 8, 1, 1, 0})});
    auto pattern = make_pattern(6, 24);
    for (int module = 1; module <= 6; ++module) {
        const auto track = static_cast<std::uint32_t>(module - 1);
        cell(pattern, track, track) = note(30 + module * 5, module);
        cell(pattern, track, track + 9) = note(60 - module * 4, module);
    }
    cell(pattern, 1, 18) = note(core::NoteEvent::note_off, -1);
    place(song, std::move(pattern), 0);
    return song;
}

/// One soloed synth among others.
inline core::Project solo_song() {
    auto solo = make_generator({128, 1, 128, 0, 0, 8, 0, 1, 0});
    solo.flags |= core::Module::flag_solo | core::Module::flag_mute;
    auto song = make_song({make_output({1, 2}), make_generator(), solo});
    auto pattern = make_pattern(2, 8);
    cell(pattern, 0, 0) = note(40, 1);
    cell(pattern, 1, 2) = note(52, 2);
    place(song, std::move(pattern), 0);
    return song;
}

/// Changes or removes the slides that the archive plays differently from SunVox 2, which our engine
/// follows: those that could lead below C0, where the archive stops them, and those that repeat a
/// speed when there was none. For notes tuned down by at most 13 semitones, and at most 12 ticks
/// per line.
inline void keep_slides_as_in_archive(core::Pattern& pattern) {
    constexpr int lowest_tuning = 13;
    constexpr int most_ticks = 12;
    constexpr int semitone = 64;
    for (std::uint32_t track = 0; track < pattern.tracks; ++track) {
        int speed = 0;
        int lowest = 0;    // That the pitch can be by now.
        bool down = false; // Where 03 leads without a note.
        for (std::uint32_t line = 0; line < pattern.lines; ++line) {
            auto& event = cell(pattern, track, line);
            const bool slides = event.effect >= 0x01 && event.effect <= 0x03;
            if (slides && event.value == 0 && speed == 0) {
                event.value = 1;
            }
            if (slides && event.value != 0) {
                speed = event.value;
            }
            if (event.note > 0 && event.note < core::NoteEvent::note_off) {
                const int pitch = (event.note - 1 - lowest_tuning) * semitone;
                lowest = event.effect == 0x03 ? std::min(lowest, pitch) : pitch;
                down = down && event.effect != 0x03;
            }
            if (event.effect == 0x02 || (event.effect == 0x03 && down)) {
                if (lowest - speed * most_ticks < 0) {
                    event.effect = 0;
                    event.value = 0;
                } else {
                    lowest -= speed * most_ticks;
                    down = true;
                }
            } else if (event.effect == 0x01) {
                down = false;
            }
        }
    }
}

/// Random cells over modules with random settings, to reach combinations nobody thought of.
inline core::Project random_song(std::uint32_t seed) {
    std::mt19937 generator(seed);
    // std::uniform_int_distribution differs between standard libraries.
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(generator() % static_cast<unsigned>(high - low + 1));
    };
    std::vector<core::Module> modules{make_output({1, 2, 3})};
    for (int i = 1; i <= 3; ++i) {
        // Either no envelope at all or no short release.
        const bool enveloped = pick(0, 2) != 0;
        const int attack = enveloped ? pick(0, 512) : 0;
        const int release = enveloped ? pick(16, 512) : 0;
        modules.push_back(
            make_generator({pick(0, 256), pick(0, 4), pick(0, 256), attack, release, pick(1, 16),
                            pick(0, 1), pick(0, 1), i < 3 && pick(0, 1) == 1 ? pick(0, 256) : 0},
                           i < 3 ? std::vector<std::int32_t>{i + 1} : std::vector<std::int32_t>{}));
        modules.back().finetune = pick(-256, 256);
        modules.back().relative_note = pick(-12, 12);
    }
    auto song = make_song(std::move(modules));
    // A single pattern keeps the archived engine's noise predictable; see reference_compare.cpp.
    auto pattern = make_pattern(8, 64);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        for (std::uint32_t track = 0; track < pattern.tracks; ++track) {
            auto& event = cell(pattern, track, line);
            const int kind = pick(0, 9);
            if (kind < 2) {
                event = note(pick(1, 120), pick(1, 3), pick(0, 129));
            } else if (kind == 2) {
                event = note(core::NoteEvent::note_off, -1);
            } else if (kind == 3) {
                event.velocity = static_cast<std::uint8_t>(pick(1, 129));
            }
            const int extra = pick(0, 7);
            if (extra == 0) {
                int number = pick(1, 9);
                if (number == 4 || number == 5) {
                    number = 1; // Envelope changes are covered by controller_song().
                }
                event.controller = static_cast<std::uint8_t>(number);
                event.value =
                    static_cast<std::uint16_t>(number == 2                 ? pick(0, 4)
                                               : number == 6 || number > 6 ? pick(0, 20)
                                                                           : pick(0, 0x8000));
                if (event.note == 0 && pick(0, 1) == 1) {
                    event.module = static_cast<std::uint16_t>(pick(2, 4));
                }
            } else if (extra <= 3) {
                constexpr std::uint8_t effects[]{0x01, 0x02, 0x03, 0x08, 0x0A};
                event.effect = effects[pick(0, 4)];
                event.value = static_cast<std::uint16_t>(event.effect == 0x08
                                                             ? pick(0, 12) * 256 + pick(0, 12)
                                                         : event.effect == 0x0A ? pick(0, 0x0808)
                                                                                : pick(0, 0x80));
            } else if (track == 7 && pick(0, 7) == 0) {
                event.effect = 0x0F;
                event.value =
                    static_cast<std::uint16_t>(pick(0, 1) == 0 ? pick(0, 12) : pick(80, 255));
            }
        }
    }
    keep_slides_as_in_archive(pattern);
    place(song, std::move(pattern), 0);
    return song;
}

/// Kicker envelopes. Where several voices sound, releases aren't too short: the archived engine
/// plays the last frame of a voice only if another one sounds before it.
inline core::Project kicker_song() {
    auto tuned = make_synth("Kicker", {200, 1, 60, 0, 60, 300, 600, 1, 1});
    tuned.relative_note = 7;
    auto song = make_song({make_output({1, 2, 3, 4}), make_synth("Kicker"), tuned,
                           make_synth("Kicker", {256, 0, 190, 100, 200, 0, 0, 4, 1}),
                           make_synth("Kicker", {90, 0, 128, 300, 500, 0, 1024, 3, 0})});
    auto pattern = make_pattern(8, 48);
    for (std::uint32_t line = 0; line < 48; line += 2) {
        const auto module = static_cast<int>(line / 2 % 4) + 1;
        cell(pattern, line / 2 % 8, line) =
            note(20 + static_cast<int>(line * 5 % 60), module, 129 - static_cast<int>(line));
    }
    cell(pattern, 0, 3) = note(core::NoteEvent::note_off, -1);
    cell(pattern, 2, 5) = note(core::NoteEvent::note_off, -1);
    cell(pattern, 1, 3) = effect(0x01, 0x30);
    cell(pattern, 2, 7) = control(2, 1); // Only for one note.
    cell(pattern, 3, 9) = control(1, 0x3000, 3);
    cell(pattern, 4, 11) = control(3, 0x7000, 3);
    cell(pattern, 5, 13) = control(5, 0x3000, 1);
    cell(pattern, 5, 17) = control(6, 0x2000, 1);
    cell(pattern, 5, 21) = control(7, 0x6000, 1);
    cell(pattern, 5, 25) = control(4, 0x1000, 1);
    cell(pattern, 5, 29) = control(9, 1, 1);
    cell(pattern, 5, 33) = control(2, 1, 1);
    cell(pattern, 6, 45).note = 129;
    place(song, std::move(pattern), 0);
    return song;
}

/// FM settings in all modes. As above, a voice only ends where it is the first to sound. The
/// modulator's attack, decay and release are never all zero: the archived engine then reads outside
/// its table.
inline core::Project fm_song() {
    auto song = make_song(
        {make_output({1, 2, 3, 4}), make_synth("FM"),
         make_synth("FM", {200, 256, 80, 2, 3, 90, 0, 60, 100, 40, 5, 200, 30, 90, 2, 1, 1}),
         make_synth("FM", {128, 128, 180, 0, 5, 0, 10, 0, 256, 512, 0, 0, 200, 1, 0, 16, 2}),
         make_synth("FM", {90, 200, 100, 16, 0, 256, 300, 512, 0, 512, 512, 0, 0, 512, 4, 8, 3})});
    song.modules[1]->controllers = {128, 48, 128, 1, 1, 0, 32, 32, 128, 64, 32, 32, 128, 64, 0, 1};
    auto pattern = make_pattern(8, 48);
    for (std::uint32_t line = 0; line < 40; line += 2) {
        const auto module = static_cast<int>(line / 2 % 4) + 1;
        cell(pattern, line / 2 % 8, line) =
            note(25 + static_cast<int>(line * 7 % 70), module, 129 - static_cast<int>(line));
    }
    cell(pattern, 0, 5) = note(core::NoteEvent::note_off, -1);
    cell(pattern, 1, 7) = note(core::NoteEvent::note_off, -1);
    cell(pattern, 1, 11) = effect(0x01, 0x20);
    cell(pattern, 2, 13) = effect(0x0A, 0x0002);
    for (int number = 1; number <= 15; ++number) {
        // Module 1 has a single voice, so changing its envelopes is safe.
        cell(pattern, 7, static_cast<std::uint32_t>(number * 2 + 1)) =
            control(number, 0x1000 + number * 0x0600, 1);
    }
    cell(pattern, 6, 35) = control(17, 2, 1);
    cell(pattern, 6, 37) = control(17, 3, 1);
    place(song, std::move(pattern), 0);
    return song;
}

/// Short and long notes from two sides into one effect, whose controllers change on the way.
/// Each change has a controller number and a value, and they come every second line.
inline core::Project effect_module_song(const char* type, std::vector<std::int32_t> settings,
                                        const std::vector<std::pair<int, int>>& changes) {
    auto song = make_song({make_output({1}), make_effect(type, std::move(settings), {2, 3}),
                           make_generator({200, 1, 40, 0, 100, 4, 0, 1, 0}),
                           make_generator({120, 0, 220, 30, 60, 4, 0, 1, 0})});
    auto pattern = make_pattern(3, 8 + 2 * static_cast<std::uint32_t>(changes.size()));
    for (std::uint32_t line = 0; line < pattern.lines; line += 3) {
        cell(pattern, 0, line) = note(30 + static_cast<int>(line * 5 % 40), 2);
        if (line + 1 < pattern.lines) {
            cell(pattern, 1, line + 1) = note(50 + static_cast<int>(line * 3 % 30), 3);
        }
        if (line % 2 == 0 && line + 2 < pattern.lines) {
            cell(pattern, 0, line + 2) = note(core::NoteEvent::note_off, -1);
        }
    }
    std::uint32_t line = 5;
    for (const auto& [number, value] : changes) {
        cell(pattern, 2, line) = control(number, value, 1);
        line += 2;
    }
    cell(pattern, 2, 3).effect = 0x0F; // A new tempo.
    cell(pattern, 2, 3).value = 140;
    cell(pattern, 2, pattern.lines - 2).note = 130; // Clears the effect's memory.
    place(song, std::move(pattern), 0);
    return song;
}

/// Songs with one effect each. Mono modes are only turned on, never off: the archived engine then
/// reads old data in the right channel until its next block. Some settings are left out because
/// SunVox 2 treats them differently, and we follow it: a Delay's times at their ends (0 and 256
/// last a frame longer), a Reverb's smaller widths, and a Filter that mixes at less than the full
/// volume, raises its volume slowly, is closed, or begins with other settings than its defaults.
/// The LFO is missing, because all its waves differ, and so are the Flanger, which reads its delay
/// between two frames, and the Loop, which begins with the first sound and fades from the last
/// repeat.
inline void add_effect_songs(std::vector<NamedSong>& songs) {
    songs.push_back({"delay", effect_module_song("Delay", {256, 200, 100, 255, 256, 90, 0, 0},
                                                 {{3, 0x7000},
                                                  {4, 0x0100},
                                                  {1, 0x1000},
                                                  {8, 1},
                                                  {2, 0x8000},
                                                  {5, 0x2000},
                                                  {6, 0x8000},
                                                  {7, 1},
                                                  {2, 0},
                                                  {1, 0x8000}})});
    songs.push_back({"echo", effect_module_song("Echo", {256, 128, 160, 40, 1},
                                                {{4, 0x0800},
                                                 {3, 0x8000},
                                                 {5, 0},
                                                 {1, 0x3000},
                                                 {3, 0x5000},
                                                 {4, 0x3000},
                                                 {5, 1},
                                                 {2, 0x8000},
                                                 {4, 0x0123},
                                                 {4, 0},
                                                 {1, 0}})});
    // Without a lower frequency: SunVox 2 holds samples at other frames than the archived engine.
    songs.push_back({"distortion", effect_module_song("Distortion", {128, 0, 128, 16, 44100},
                                                      {{2, 1},
                                                       {3, 0x7000},
                                                       {4, 5},
                                                       {3, 0},
                                                       {4, 1},
                                                       {1, 0x7000},
                                                       {4, 16},
                                                       {3, 0x1234},
                                                       {3, 0x8000},
                                                       {2, 0}})});
    const std::vector<std::pair<int, int>> filter_changes{
        {2, 0x1000}, {3, 0x7000}, {4, 1},      {5, 0x0100}, {7, 0x6000}, {4, 2},
        {8, 0x5000}, {4, 3},      {2, 0x7000}, {8, 0},      {3, 0},      {8, 0x8000},
        {1, 0x2000}, {4, 0},      {2, 0x40},   {1, 0},      {5, 0},      {2, 0x4000},
        {5, 0x8000}, {1, 0x7000}, {3, 0x8000}, {7, 0x0800}, {4, 1}};
    for (int mode = 0; mode < 4; ++mode) {
        songs.push_back(
            {"filter" + std::to_string(mode),
             effect_module_song("Filter", {256, 14000, 0, 0, 256, mode, 0, 256}, filter_changes)});
    }
    // From high to low quality and back, then to mono.
    songs.push_back(
        {"filter_modes",
         effect_module_song("Filter", {256, 14000, 0, 3, 20, 0, 0, 200},
                            {{2, 0x0840}, {3, 0x4B4C}, {6, 2}, {4, 1}, {6, 0}, {4, 0}, {6, 1}})});
    songs.push_back({"vocal_filter", effect_module_song("Vocal filter", {256, 128, 128, 5, 0, 0, 0},
                                                        {{5, 0x1000},
                                                         {6, 1},
                                                         {5, 0x3000},
                                                         {2, 0},
                                                         {6, 2},
                                                         {3, 0},
                                                         {4, 2},
                                                         {5, 0x5000},
                                                         {2, 0x8000},
                                                         {6, 3},
                                                         {4, 5},
                                                         {1, 0},
                                                         {5, 0x8000},
                                                         {1, 0x8000},
                                                         {3, 0x8000},
                                                         {7, 1}})});
    songs.push_back({"reverb", effect_module_song("Reverb", {256, 64, 256, 128, 256, 0, 0},
                                                  {{2, 0x8000},
                                                   {4, 0},
                                                   {3, 0},
                                                   {7, 2},
                                                   {4, 0x8000},
                                                   {1, 0},
                                                   {6, 1},
                                                   {6, 0},
                                                   {3, 0x6000},
                                                   {7, 0},
                                                   {1, 0x7000},
                                                   {7, 3},
                                                   {2, 0x3000},
                                                   {7, 1}})});
}

/// Spectra of all types and sizes, in all modes. Releases aren't too short, as above, and there is
/// always an envelope: without one, the archived engine lets a released voice go on if another one
/// sounds before it.
inline core::Project spectravoice_song() {
    const auto make = [](std::vector<std::int32_t> controllers, std::vector<Harmonic> harmonics) {
        auto module = make_synth("SpectraVoice", std::move(controllers));
        module.data = harmonic_data(harmonics);
        return module;
    };
    auto song =
        make_song({make_output({1, 2, 3, 4, 5, 6, 7}), make_synth("SpectraVoice"),
                   make({200, 60, 0, 100, 4, 0, 1, 0}, {{440, 255, 0, 0}, {900, 120, 40, 1}}),
                   make({128, 190, 50, 60, 8, 1, 1, 1}, {{1098, 200, 3, 2}, {3000, 90, 200, 6}}),
                   make({100, 128, 10, 300, 2, 2, 0, 2}, {{500, 255, 10, 3}, {22050, 255, 255, 0}}),
                   make({256, 100, 0, 40, 16, 3, 1, 3}, {{0, 255, 9, 1}, {700, 200, 1, 4}}),
                   make({90, 128, 200, 200, 8, 4, 1, 4}, {{1098, 255, 3, 5}, {60, 100, 0, 6}}),
                   make({128, 128, 0, 20, 1, 4, 0, 0}, {{2000, 255, 60, 6}})});
    auto pattern = make_pattern(8, 48);
    for (std::uint32_t line = 0; line < 44; ++line) {
        cell(pattern, line % 7, line) =
            note(20 + static_cast<int>(line * 7 % 80), static_cast<int>(line % 7) + 1,
                 129 - static_cast<int>(line * 2));
    }
    cell(pattern, 0, 5) = note(core::NoteEvent::note_off, -1);
    cell(pattern, 1, 6) = note(core::NoteEvent::note_off, -1);
    cell(pattern, 2, 7) = control(2, 0x1000);
    cell(pattern, 3, 8) = effect(0x01, 0x30);
    cell(pattern, 4, 9) = effect(0x0A, 0x0004);
    const std::vector<std::pair<int, int>> changes{
        {1, 0x5000}, {2, 0x7000}, {3, 0x1000}, {4, 0x2000}, {6, 0},  {6, 2},
        {9, 1},      {10, 3000},  {11, 100},   {12, 9},     {13, 4}, {8, 3},
        {6, 4},      {2, 0x4000}, {3, 0},      {9, 0},      {7, 0},  {1, 0x8000}};
    std::uint32_t line = 4;
    for (const auto& [number, value] : changes) {
        cell(pattern, 7, line) = control(number, value, 2);
        line += 2;
    }
    place(song, std::move(pattern), 0);
    return song;
}

/// Samples of every format and loop. Two things are avoided. The end of a float sample without a
/// loop, after which the archived engine repeats its last value until the end of the block. And
/// ping-pong loops that reach the end of their sample, where it may drop the voice.
inline core::Project sampler_song(int format) {
    std::vector<core::Module> modules{make_output({1, 2, 3, 4, 5, 6})};
    for (int i = 0; i < 6; ++i) {
        SampleData sample{.format = format, .stereo = i % 2 == 1, .frames = 9000};
        sample.loop = format == 2 ? 1 + i / 2 % 2 : i / 2;
        sample.loop_start = 1000 + 777 * static_cast<std::uint32_t>(i);
        sample.loop_length = i < 4 ? 3001 : 37;
        sample.finetune = 20 * i - 50;
        sample.relative_note = 12 - 3 * i;
        sample.panning = 60 + 30 * i;
        InstrumentData instrument;
        instrument.samples = {sample};
        auto module = make_synth("Sampler", {256, 128, i < 3 ? 1 : 0, i % 3 == 0 ? 0 : 1, 8});
        module.finetune = 17 * i;
        module.data = instrument_data(instrument);
        modules.push_back(std::move(module));
    }
    auto song = make_song(std::move(modules));
    auto pattern = make_pattern(8, 48);
    for (std::uint32_t line = 0; line < 46; ++line) {
        cell(pattern, line % 6, line) =
            note(40 + static_cast<int>(line * 7 % 60), static_cast<int>(line % 6) + 1,
                 129 - static_cast<int>(line));
        if (line % 4 == 3) {
            cell(pattern, line % 6, line).effect = 0x09;
            cell(pattern, line % 6, line).value = static_cast<std::uint16_t>(line);
        }
    }
    cell(pattern, 6, 4) = control(1, 0x7000, 1);
    cell(pattern, 6, 6) = control(2, 0x1000, 2);
    cell(pattern, 6, 8) = control(3, 0, 1);
    cell(pattern, 6, 10) = control(4, 1, 1);
    cell(pattern, 6, 12) = control(4, 0, 2);
    cell(pattern, 6, 14) = control(3, 1, 4);
    cell(pattern, 6, 16) = control(1, 0, 3);
    cell(pattern, 6, 18) = control(1, 0x4000, 3);
    cell(pattern, 6, 20).effect = 0x0F;
    cell(pattern, 6, 20).value = 171;
    cell(pattern, 6, 32).note = 129;
    place(song, std::move(pattern), 0);
    return song;
}

/// Random instruments with several samples, envelopes and vibrato, played with random effects.
inline core::Project random_sampler_song(std::uint32_t seed) {
    std::mt19937 generator(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(generator() % static_cast<unsigned>(high - low + 1));
    };
    const auto make_envelope = [&] {
        EnvelopeData envelope;
        envelope.flags = pick(0, 7);
        int tick = 0;
        for (int i = pick(2, 12); i > 0; --i) {
            envelope.points.emplace_back(tick, pick(0, 64));
            tick += pick(1, 30);
        }
        const int last = static_cast<int>(envelope.points.size()) - 1;
        envelope.sustain = pick(0, last);
        envelope.loop_start = pick(0, last);
        envelope.loop_end = pick(envelope.loop_start, last);
        return envelope;
    };
    std::vector<core::Module> modules{make_output({1, 2, 3})};
    for (int i = 0; i < 3; ++i) {
        InstrumentData instrument;
        for (int s = pick(1, 4); s > 0; --s) {
            SampleData sample{.format = pick(0, 2), .stereo = pick(0, 1) == 1};
            sample.frames = static_cast<std::uint32_t>(pick(3000, 20000));
            sample.loop = pick(sample.format == 2 ? 1 : 0, 2);
            sample.loop_start = static_cast<std::uint32_t>(pick(0, 1000));
            sample.loop_length = static_cast<std::uint32_t>(pick(1, 1900));
            sample.volume = pick(0, 64);
            sample.finetune = pick(-128, 127);
            sample.panning = pick(0, 255);
            sample.relative_note = pick(-24, 24);
            instrument.samples.push_back(sample);
        }
        const int last = static_cast<int>(instrument.samples.size()) - 1;
        for (auto& number : instrument.sample_of_note) {
            number = pick(0, last);
        }
        instrument.volume = make_envelope();
        instrument.panning = make_envelope();
        instrument.vibrato_type = pick(0, 3);
        instrument.vibrato_sweep = pick(0, 1) * pick(0, 255);
        instrument.vibrato_depth = pick(0, 1) * pick(0, 15);
        instrument.vibrato_rate = pick(0, 63);
        instrument.fadeout = pick(0, 4000);
        instrument.level = pick(0, 64);
        instrument.finetune = pick(-128, 127);
        instrument.relative_note = pick(-12, 12);
        auto module = make_synth("Sampler",
                                 {pick(0, 512), pick(0, 256), pick(0, 1), pick(0, 1), pick(1, 16)});
        module.finetune = pick(-256, 256);
        module.relative_note = pick(-12, 12);
        module.data = instrument_data(instrument);
        modules.push_back(std::move(module));
    }
    auto song = make_song(std::move(modules));
    song.bpm = pick(60, 250);
    auto pattern = make_pattern(8, 64);
    for (auto& event : pattern.events) {
        const int kind = pick(0, 9);
        if (kind < 2) {
            event = note(pick(1, 110), pick(1, 3), pick(0, 129));
        } else if (kind == 2) {
            event = note(core::NoteEvent::note_off, -1);
        } else if (kind == 3) {
            event.velocity = static_cast<std::uint8_t>(pick(1, 129));
        }
        const int extra = pick(0, 11);
        if (extra == 0) {
            const int number = pick(1, 4);
            event.controller = static_cast<std::uint8_t>(number);
            event.value = static_cast<std::uint16_t>(number < 3 ? pick(0, 0x8000) : pick(0, 1));
        } else if (extra <= 4) {
            constexpr std::uint8_t effects[]{0x01, 0x02, 0x03, 0x08, 0x09, 0x0A};
            event.effect = effects[pick(0, 5)];
            event.value =
                static_cast<std::uint16_t>(event.effect == 0x08   ? pick(0, 12) * 256 + pick(0, 12)
                                           : event.effect == 0x0A ? pick(0, 0x0808)
                                                                  : pick(0, 0x80));
        }
    }
    keep_slides_as_in_archive(pattern);
    place(song, std::move(pattern), 0);
    return song;
}

/// Synths with a single voice into a chain of two random effects, with random changes.
inline core::Project random_effect_song(std::uint32_t seed) {
    std::mt19937 generator(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(generator() % static_cast<unsigned>(high - low + 1));
    };
    struct Setting {
        int low;
        int high;
        bool numeric = false; ///< Automation gives the value itself.
        bool fixed = false;   ///< See add_effect_songs().
        bool inside = false;  ///< A Delay's time: keeps away from the ends and from other_time().
        /// Of a Filter, which SunVox 2 starts at its settings and the archived engine at these.
        std::optional<std::int32_t> start{};
        std::int32_t lowest_change = 0; ///< In automation. SunVox 2 fades a closed Filter.
    };
    struct Type {
        const char* name;
        std::vector<Setting> settings;
    };
    const Setting level{0, 256};
    const Setting toggle{0, 1, true};
    const Setting fixed_toggle{0, 1, true, true};
    const Setting time{0, 512};
    const Setting inside{1, 255, false, false, true};
    const std::vector<Type> effects{
        {"Delay", {time, time, inside, inside, level, level, fixed_toggle, toggle}},
        {"Echo", {level, level, level, level, toggle}},
        // The LFO, the Loop and the Flanger are left out: see add_effect_songs().
        // SunVox 2 holds samples at other frames, so the Distortion's frequency stays.
        {"Distortion", {level, toggle, level, {1, 16, true}, {44100, 44100, true, true}}},
        // The archived engine rounds the volume times the mix, unlike SunVox 2.
        {"Filter",
         {{256, 256, true, true},
          {.low = 0, .high = 14000, .start = 14000, .lowest_change = 0x40},
          {.low = 0, .high = 1530, .start = 0},
          {0, 3, true},
          level,
          {0, 3, true, true},
          {.low = 0, .high = 14000, .start = 0, .lowest_change = 0x40},
          level}},
        {"Vocal filter", {time, level, level, {1, 5, true}, level, {0, 3, true}, fixed_toggle}},
        // A smaller width sounds different since SunVox 2.
        {"Reverb",
         {level, level, level, level, {256, 256, true, true}, toggle, {0, 3, true, true}}}};
    const Type kicker{
        "Kicker",
        {level, toggle, level, time, time, {0, 1024}, {0, 1024}, {1, 1, true, true}, toggle}};
    const Setting multiplier{0, 16};
    const Type fm{"FM",
                  {level,
                   level,
                   level,
                   multiplier,
                   multiplier,
                   level,
                   time,
                   time,
                   level,
                   time,
                   time,
                   time,
                   level,
                   time,
                   {0, 4},
                   {1, 1, true, true},
                   {0, 3, true, true}}};
    // SunVox 2 rounds these times of a Delay once and the archived engine twice, so that they are a
    // frame apart at 44100 Hz.
    const auto other_time = [](int value) {
        constexpr std::array rounded{94, 107, 175, 188, 201, 214, 227};
        return std::ranges::find(rounded, value) != rounded.end() ? value - 1 : value;
    };
    const auto values = [&](const Type& type) {
        std::vector<std::int32_t> result;
        for (const auto& setting : type.settings) {
            const int value = pick(setting.low, setting.high);
            result.push_back(setting.inside ? other_time(value) : setting.start.value_or(value));
        }
        return result;
    };
    const int last = static_cast<int>(effects.size()) - 1;
    const auto& first = effects[static_cast<std::size_t>(pick(0, last))];
    const auto& second = effects[static_cast<std::size_t>(pick(0, last))];
    const std::vector<const Type*> types{&second, &first, &kicker, &fm};
    auto song = make_song({make_output({1, 4}), make_effect(second.name, values(second), {2}),
                           make_effect(first.name, values(first), {3, 4}),
                           make_synth("Kicker", values(kicker)), make_synth("FM", values(fm))});
    auto pattern = make_pattern(4, 64);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        for (std::uint32_t track = 0; track < 2; ++track) {
            const int kind = pick(0, 5);
            if (kind < 2) {
                cell(pattern, track, line) =
                    note(pick(10, 100), 3 + static_cast<int>(track), pick(0, 129));
            } else if (kind == 2) {
                cell(pattern, track, line) = note(core::NoteEvent::note_off, -1);
            }
        }
        const int module = pick(1, 4);
        const auto& settings = types[static_cast<std::size_t>(module - 1)]->settings;
        const int number = pick(1, static_cast<int>(settings.size()));
        const auto& setting = settings[static_cast<std::size_t>(number - 1)];
        if (!setting.fixed && pick(0, 1) == 1) {
            const int value = setting.numeric  ? pick(setting.low, setting.high)
                              : setting.inside ? other_time(pick(1, 255)) * 0x80 + pick(0, 0x7F)
                                               : std::max(pick(0, 0x8000), setting.lowest_change);
            cell(pattern, 2, line) = control(number, value, module);
        }
    }
    place(song, std::move(pattern), 0);
    return song;
}

inline std::vector<NamedSong> playback_songs() {
    std::vector<NamedSong> songs;
    songs.push_back({"waveforms", waveform_song()});
    songs.push_back({"envelopes", envelope_song()});
    songs.push_back({"effects", effect_song()});
    songs.push_back({"controllers", controller_song()});
    songs.push_back({"timeline", timeline_song()});
    songs.push_back({"routing", routing_song()});
    songs.push_back({"solo", solo_song()});
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        songs.push_back({"random" + std::to_string(seed), random_song(seed)});
    }
    songs.push_back({"kicker", kicker_song()});
    songs.push_back({"fm", fm_song()});
    add_effect_songs(songs);
    songs.push_back({"spectravoice", spectravoice_song()});
    for (int format = 0; format < 3; ++format) {
        songs.push_back({"sampler" + std::to_string(format), sampler_song(format)});
    }
    for (std::uint32_t seed = 1; seed <= 40; ++seed) {
        songs.push_back({"instrument" + std::to_string(seed), random_sampler_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 80; ++seed) {
        songs.push_back({"chain" + std::to_string(seed), random_effect_song(seed)});
    }
    return songs;
}

/// Effects that the archived engine doesn't have, at random. Jumps go forwards or a little back.
inline core::Project later_effects_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    auto song = make_song({make_output({4, 5}), make_generator({128, 0, 128, 0, 60}),
                           make_synth("FM"), make_synth("Kicker"), make_effect("Echo", {}, {1, 2}),
                           make_effect("Distortion", {}, {3})});
    song.bpm = 200;
    song.ticks_per_line = pick(1, 5);
    constexpr int tracks = 6;
    auto pattern = make_pattern(tracks, 48);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        for (std::uint32_t track = 0; track < tracks; ++track) {
            auto& event = cell(pattern, track, line);
            if (pick(0, 2) == 0) {
                event = note(pick(0, 9) == 0 ? 128 : pick(30, 90), pick(1, 3), pick(0, 129));
            }
            const int value = pick(0, 0x0FFF);
            switch (pick(0, 9)) {
            case 0:
                event.effect = static_cast<std::uint8_t>(pick(0x04, 0x07));
                event.value = static_cast<std::uint16_t>(value * 4);
                break;
            case 1:
                event.effect = static_cast<std::uint8_t>(pick(0x11, 0x15));
                // Mostly the flags of effects, or the synths would be silent.
                event.module = static_cast<std::uint16_t>(pick(0, 4) == 0 ? 0 : pick(5, 6));
                event.value = static_cast<std::uint16_t>(value);
                break;
            case 2:
                event.effect = static_cast<std::uint8_t>(pick(0, 1) == 0 ? 0x19 : 0x1A);
                event.value = static_cast<std::uint16_t>(pick(0, 3));
                break;
            case 3:
                event.effect = static_cast<std::uint8_t>(pick(0x1C, 0x1D));
                event.value = static_cast<std::uint16_t>(
                    pick(0, 1) * 0x1000 * (0x1D - event.effect) + pick(0, 4));
                break;
            case 4:
                event.effect = static_cast<std::uint8_t>(pick(0x20, 0x21));
                event.value = static_cast<std::uint16_t>(value * 8);
                break;
            case 5:
                event = control(pick(1, 8), value * 8, pick(1, 5));
                event.effect = static_cast<std::uint8_t>(pick(0x22, 0x23));
                break;
            case 6:
                event.effect = static_cast<std::uint8_t>(pick(0x24, 0x29));
                event.value = static_cast<std::uint16_t>(pick(0, 5));
                break;
            case 7:
            case 8:
                event.effect = static_cast<std::uint8_t>(pick(0x40, 0x5F));
                break;
            default:
                if (track == 0 && line % 8 == 7) {
                    event = effect(0x32, pick(0, 3));
                    cell(pattern, 1, line) = effect(0x31, pick(0, 20));
                } else if (track == 0) {
                    event = effect(pick(0, 1) == 0 ? 0x34 : 0x1F, 0x00F0);
                    event.value = static_cast<std::uint16_t>(event.value + pick(0, 0x0F));
                }
                break;
            }
        }
    }
    cell(pattern, 0, 0) = note(60, 1);
    place(song, std::move(pattern), 0);
    place_clone(song, 0, 20);
    return song;
}

/// The note commands "set pitch", "previous track" and "stop module", at random.
inline core::Project note_command_song(std::uint32_t seed) {
    using core::NoteEvent;
    auto song = later_effects_song(seed);
    song.modules[4]->controllers.clear();
    std::mt19937 random(seed + 1000);
    for (auto& event : std::get<core::Pattern>(song.patterns[0].content).events) {
        switch (random() % 8) {
        case 0:
            event.note = NoteEvent::set_pitch;
            event.module = static_cast<std::uint16_t>(2 + random() % 3);
            // Its pitch would be the parameter of a jump or the tempo, which could end the song.
            if (event.effect == 0x1F || (event.effect >= 0x30 && event.effect < 0x40)) {
                event.effect = 0;
            }
            event.value = static_cast<std::uint16_t>(0x2000 + random() % 0x4000);
            break;
        case 1:
        case 2:
            event.note = NoteEvent::previous_track;
            break;
        case 3:
            if (random() % 3 == 0) {
                event.note = NoteEvent::stop_module;
                event.module = static_cast<std::uint16_t>(random() % 7);
            }
            break;
        default:
            break;
        }
    }
    return song;
}

/// Effects that change patterns, in two patterns that copy tracks to each other, and a clone.
inline core::Project changing_patterns_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    auto song = make_song(
        {make_output({1, 2}), make_generator({128, 0, 128, 0, 60}), make_synth("Kicker")});
    song.bpm = 250;
    song.ticks_per_line = pick(1, 4);
    constexpr int tracks = 6;
    constexpr std::array names{"0A", "0B"};
    for (std::size_t i = 0; i < names.size(); ++i) {
        auto pattern = make_pattern(tracks, static_cast<std::uint32_t>(pick(13, 24)));
        pattern.name = names[i];
        for (std::uint32_t line = 0; line < pattern.lines; ++line) {
            // The first track has the settings of random values.
            cell(pattern, 0, line).value =
                static_cast<std::uint16_t>(line % 3 == 2 ? pick(0, 1) : pick(30, 90));
            for (std::uint32_t track = 1; track < tracks; ++track) {
                auto& event = cell(pattern, track, line);
                if (pick(0, 2) == 0) {
                    event = note(pick(0, 9) == 0 ? 128 : pick(30, 90), pick(1, 2), pick(0, 129));
                    event.effect =
                        static_cast<std::uint8_t>(pick(0, 3) == 0 ? pick(0x41, 0x5F) : 0);
                } else if (pick(0, 3) == 0) {
                    const int target = pick(1, tracks - 1);
                    switch (pick(0x38, 0x3D)) {
                    case 0x38:
                        event = effect(0x38, target << 8 | pick(0, 255));
                        break;
                    case 0x39:
                        event = effect(0x39, target << 8 | pick(1, 30));
                        break;
                    case 0x3A:
                        event = effect(0x3A, target << 8 | pick(1, 14));
                        break;
                    case 0x3B:
                        event = effect(0x3B, target << 8 | pick(0x0A, 0x0B));
                        break;
                    case 0x3C:
                        event = effect(0x3C, target << 8 | pick(0x0A, 0x0B));
                        break;
                    default:
                        event = effect(0x3D, pick(0, 3) * 3 << 8 | target);
                        break;
                    }
                }
            }
        }
        place(song, std::move(pattern), static_cast<std::int32_t>(i) * 16);
    }
    place_clone(song, 0, 40);
    place_clone(song, 1, 60);
    return song;
}

/// Modules that send events, with random settings, in chains and next to each other.
inline core::Project event_module_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    std::vector<std::byte> targets(16 * 32);
    for (std::size_t i = 0; i < 16; ++i) {
        targets[i * 32 + 5] = std::byte{0x80}; // Up to 0x8000.
        targets[i * 32 + 8] = static_cast<std::byte>(pick(1, 6));
        targets[i * 32 + 12] = static_cast<std::byte>(pick(0, 3) == 0 ? 1 : 0);
    }
    auto multictl = make_effect("MultiCtl", {0, 256, 32768, 16384, pick(0, 2) * 500, 150}, {});
    multictl.data = {{0, targets, std::nullopt, std::nullopt}};
    auto multisynth = make_module(
        "MultiSynth", 0x08,
        {128 + pick(-12, 12), pick(0, 1) * 200, 256, 256, 0, pick(0, 1) * 20000, 0, 256}, {});
    std::vector<std::byte> options(8);
    options[3] = static_cast<std::byte>(pick(0, 3) == 0 ? 1 : 0);
    options[4] = static_cast<std::byte>(pick(0, 3) << 6);
    options[5] = static_cast<std::byte>(pick(0, 1));
    multisynth.data = {{1, options, std::nullopt, std::nullopt}};
    auto song = make_song({
        make_output({5, 6, 7, 12}),
        multisynth,
        make_module("Glide", 0x08, {pick(50, 1000), 150, pick(0, 1), pick(0, 1)}, {1}),
        make_module("Pitch2Ctl", 0x08, {1, pick(0, 2), 30, 60, 0, 32768, 2}, {1}),
        multictl,
        make_generator({128, 0, 128, 0, 60}, {2}),
        make_module("FM", 0x08, {}, {1, 3, 4}),
        make_effect("Filter", {}, {5, 4, 8, 9}),
        make_effect("Sound2Ctl", {pick(50, 400), 1, 1, 512, 128, pick(0, 1), 0, 32768, 2}, {5}),
        make_module("Velocity2Ctl", 0x08, {1, 0, 32768, 16384, 4}, {}),
        make_module("Ctl2Note", 0x08, {0, 40, 24}, {4, 11}),
        make_module("Pitch2Ctl", 0x08, {1, 0, 30, 60, 0, 32768, 1}, {}),
        make_synth("Kicker"),
    });
    song.modules[12]->inputs = {10, 1};
    song.bpm = 180;
    song.ticks_per_line = pick(1, 4);
    constexpr int tracks = 6;
    auto pattern = make_pattern(tracks, 48);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        for (std::uint32_t track = 0; track < tracks; ++track) {
            auto& event = cell(pattern, track, line);
            if (pick(0, 3) != 0) {
                continue;
            }
            constexpr int players[]{1, 1, 1, 2, 3, 9, 11, 6};
            event = note(pick(0, 4) == 0 ? 128 : pick(30, 90), players[pick(0, 7)], pick(0, 129));
            switch (pick(0, 5)) {
            case 0:
                event = control(1, pick(0, 0x8000), 4);
                break;
            case 1:
                event = control(pick(1, 8), pick(0, 0x8000), pick(1, 3));
                break;
            case 2:
                event.effect = static_cast<std::uint8_t>(pick(1, 4));
                event.value = static_cast<std::uint16_t>(pick(0, 0x100));
                break;
            case 3:
                event.effect = static_cast<std::uint8_t>(pick(0x41, 0x5F));
                break;
            default:
                break;
            }
        }
    }
    cell(pattern, 0, 0) = note(60, 1);
    place(song, std::move(pattern), 0);
    return song;
}

/// Two songs inside a song, one of them inside the other. All play and send events.
inline core::Project metamodule_song(std::uint32_t seed) {
    std::mt19937 generator(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(generator() % static_cast<std::uint32_t>(high - low + 1));
    };
    auto deepest = make_song({make_output({2, 1}), make_module("MultiSynth", 0x08, {140}, {}),
                              make_generator({100, 0, 128, 0, 40, 8, 0, 1, 0}, {1})});
    deepest.global_volume = 200;
    auto phrase = make_pattern(2, 8);
    cell(phrase, 0, 0) = note(61, 2);
    cell(phrase, 0, 3) = note(128, 2);
    cell(phrase, 1, 1) = note(pick(40, 80), 1);
    cell(phrase, 1, 2) = effect(0x0F, pick(3, 9));
    cell(phrase, 1, 5) = note(pick(40, 80), 0);
    place(deepest, std::move(phrase), 0);

    auto middle = make_song(
        {make_output({1, 3}), make_effect("Echo", {256, 100, 60, pick(10, 100), 1}, {2}),
         make_metamodule(deepest, {200, pick(1, 2), pick(0, 4), pick(60, 200), pick(2, 8), 100},
                         {InnerOption::arpeggiator}, {{2, 1, "Level"}, {1, 1}}),
         make_generator({60, 1, 128, 0, 20, 8, 0, 1, 0}, {2})});
    auto inner = make_pattern(2, 6);
    cell(inner, 0, 0) = note(pick(50, 70), 2);
    cell(inner, 0, 2) = control(6, pick(0, 0x8000), 2);
    cell(inner, 0, 4) = note(pick(50, 70), 2);
    cell(inner, 1, 3) = note(pick(50, 70), 3);
    cell(inner, 1, 5) = effect(0x31, pick(0, 3));
    place(middle, std::move(inner), 0);

    const auto options = pick(0, 1) == 0 ? std::vector<InnerOption>{InnerOption::auto_tempo}
                                         : std::vector<InnerOption>{InnerOption::apply_velocity,
                                                                    InnerOption::ignore_jumps};
    auto song =
        make_song({make_output({1, 2}),
                   make_metamodule(middle, {256, pick(1, 3), pick(1, 4), pick(80, 160), pick(3, 7)},
                                   options, {{2, 6}, {1, 4, "@1Time"}, {3, 1}}, {3}),
                   make_generator({80, 2, 128, 0, 20, 8, 0, 1, 0}, {1}),
                   make_generator({90, 3, 128, 0, 20, 8, 0, 1, 0})});
    song.bpm = 150;
    auto pattern = make_pattern(3, 48);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        for (std::uint32_t track = 0; track < pattern.tracks; ++track) {
            auto& event = cell(pattern, track, line);
            if (pick(0, 2) != 0) {
                continue;
            }
            event =
                note(pick(0, 2) == 0 ? 128 : pick(40, 80), pick(0, 3) == 0 ? 3 : 1, pick(0, 129));
            switch (pick(0, 5)) {
            case 0:
                event = control(pick(1, 8), pick(0, 0x8000), 1);
                break;
            case 1:
                event = control(3, pick(0, 4), 1);
                break;
            case 2:
                event.effect = static_cast<std::uint8_t>(pick(0x41, 0x5F));
                break;
            case 3:
                event = control(pick(0x78, 0x7F), pick(0, 1), 1);
                break;
            default:
                break;
            }
        }
    }
    cell(pattern, 0, 0) = note(60, 1);
    cell(pattern, 1, 0) = note(64, 3);
    place(song, std::move(pattern), 0);
    return song;
}

/// Short patterns that overlap on a few supertracks, with effects on each other's notes.
inline core::Project supertrack_song(std::uint32_t seed) {
    std::mt19937 generator(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(generator() % static_cast<std::uint32_t>(high - low + 1));
    };
    auto song = make_song({make_output({1, 2, 3}), make_generator({90, 0, 128, 0, 20, 8, 0, 1, 0}),
                           make_generator({90, 3, 128, 0, 60, 8, 0, 1, 0}),
                           make_generator({80, 2, 128, 10, 40, 8, 0, 1, 0})});
    song.flags = core::Project::flag_supertracks;
    song.bpm = 200;
    song.ticks_per_line = pick(1, 5);
    for (int i = 0; i < 16; ++i) {
        auto pattern = make_pattern(static_cast<std::uint32_t>(pick(1, 5)),
                                    static_cast<std::uint32_t>(pick(2, 12)));
        for (auto& event : pattern.events) {
            constexpr int effects[]{0x01, 0x02, 0x03, 0x04, 0x05, 0x08, 0x0A, 0x11,
                                    0x19, 0x1C, 0x1D, 0x24, 0x26, 0x31, 0x45, 0x5F};
            const int kind = pick(0, 7);
            if (kind <= 1) {
                event = note(pick(40, 80), pick(1, 3), pick(20, 129));
            } else if (kind == 2) {
                event = note(128, -1);
            }
            if (kind == 1 || kind == 3) {
                event.effect = static_cast<std::uint8_t>(effects[pick(0, 15)]);
                event.value = static_cast<std::uint16_t>(pick(0, 0x40));
            }
        }
        pattern.appearance = pick(0, 1) == 0 ? 0 : core::Pattern::flag_keep_notes;
        place_in_row(song, std::move(pattern), i < 3 ? 0 : pick(0, 40), pick(-1, 1));
    }
    return song;
}

/// The effects that the archive doesn't have, with random settings, and a side chain that
/// changes while it plays.
inline core::Project later_modules_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    auto song = make_song({
        make_output({7}),
        make_generator({200, pick(0, 2), 100, 0, 60}),
        make_synth("Kicker"),
        make_effect(
            "Compressor",
            {256, pick(20, 200), pick(50, 200), pick(0, 20), pick(1, 100), pick(0, 2), pick(0, 2)},
            {1, 2}),
        make_effect(
            "Vibrato",
            {256, pick(1, 256), pick(1, 2048), pick(0, 1), pick(0, 256), pick(0, 6), pick(0, 1)},
            {3}),
        make_effect("EQ", {pick(0, 512), pick(0, 512), pick(0, 512), pick(0, 1)}, {4}),
        make_effect("DC Blocker", {pick(0, 1)}, {5}),
        make_effect("Amplifier",
                    {pick(100, 400), pick(64, 192), pick(96, 160), pick(0, 1), pick(0, 256),
                     pick(0, 1), 32768, pick(1, 2), pick(12000, 20000)},
                    {6}),
    });
    song.bpm = 180;
    song.ticks_per_line = pick(1, 4);
    constexpr int tracks = 4;
    auto pattern = make_pattern(tracks, 48);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        for (std::uint32_t track = 0; track < tracks; ++track) {
            auto& event = cell(pattern, track, line);
            switch (pick(0, 9)) {
            case 0:
                event = note(pick(30, 90), pick(1, 2), pick(0, 129));
                break;
            case 1:
                event = note(pick(30, 90), 4); // Restarts the Vibrato.
                break;
            case 2:
                event = control(pick(1, 7), pick(0, 0x8000), pick(3, 4));
                break;
            case 3:
                event = control(pick(1, 9), pick(0, 0x8000), pick(5, 7));
                break;
            case 4:
                event = control(7, pick(0, 2), 3); // Another side chain.
                break;
            default:
                break;
            }
        }
    }
    cell(pattern, 0, 0) = note(60, 1);
    cell(pattern, 1, 0) = note(48, 2);
    place(song, std::move(pattern), 0);
    return song;
}

/// Two Analog Generators with random settings and options, whose controllers change while they
/// play, for single notes too.
inline core::Project analog_generator_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto synth = [&] {
        auto module = make_synth("Analog generator",
                                 {pick(80, 200),   pick(0, 16),   pick(0, 256),     pick(0, 80),
                                  pick(0, 100),    pick(0, 1),    pick(0, 1),       pick(0, 1024),
                                  pick(900, 1100), pick(0, 8),    pick(100, 14000), pick(0, 1500),
                                  pick(0, 1),      pick(0, 100),  pick(0, 100),     pick(0, 2),
                                  pick(1, 8),      pick(0, 3),    pick(0, 1) * 40,  pick(0, 32768),
                                  pick(0, 8),      pick(0, 32768)});
        std::vector<std::byte> options(15);
        for (auto& option : options) {
            option = static_cast<std::byte>(pick(0, 4) == 0 ? 1 : 0);
        }
        module.data.push_back({1, std::move(options), std::nullopt, std::nullopt});
        module.data_slots = 2;
        return module;
    };
    auto first = synth();
    auto second = synth();
    auto song = make_song({make_output({1, 2}), std::move(first), std::move(second)});
    song.bpm = 150;
    song.ticks_per_line = pick(2, 6);
    constexpr int tracks = 4;
    auto pattern = make_pattern(tracks, 48);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        for (std::uint32_t track = 0; track < tracks; ++track) {
            auto& event = cell(pattern, track, line);
            const int module = pick(1, 2);
            switch (pick(0, 9)) {
            case 0:
            case 1:
                event = note(pick(20, 100), module, pick(0, 129));
                break;
            case 2: // With a controller of its own.
                event = note(pick(20, 100), module);
                event.controller = static_cast<std::uint8_t>(pick(1, 12));
                event.value = static_cast<std::uint16_t>(pick(0, 0x8000));
                break;
            case 3:
                event = control(pick(1, 22), pick(0, 0x8000), module);
                break;
            case 4:
                event.effect = static_cast<std::uint8_t>(pick(1, 2)); // A slide.
                event.value = static_cast<std::uint16_t>(pick(0, 32));
                break;
            case 5:
                event.note = 128; // Note off.
                break;
            default:
                break;
            }
        }
    }
    cell(pattern, 0, 0) = note(48, 1);
    cell(pattern, 1, 0) = note(60, 2);
    place(song, std::move(pattern), 0);
    return song;
}

/// Three WaveShapers with random curves and settings, which change while a Generator plays
/// through them.
inline core::Project waveshaper_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto shaper = [&](int input) {
        auto module = make_module(
            "WaveShaper", 0x51,
            {pick(64, 512), pick(0, 256), pick(64, 320), pick(0, 1), pick(0, 3), pick(0, 1)},
            {input});
        std::vector<std::byte> curve(512);
        for (auto& byte : curve) {
            byte = static_cast<std::byte>(pick(0, 255));
        }
        module.data.push_back({0, std::move(curve), std::nullopt, std::nullopt});
        module.data_slots = 1;
        return module;
    };
    auto synth = make_generator({128, pick(0, 3), 128, 4, 40, 1, 4});
    auto first = shaper(1);
    auto second = shaper(1);
    auto third = shaper(2);
    auto song = make_song({make_output({3, 4}), std::move(synth), std::move(first),
                           std::move(second), std::move(third)});
    auto pattern = make_pattern(2, 32);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        if (pick(0, 2) == 0) {
            cell(pattern, 0, line) = note(pick(30, 90), 1, pick(0, 129));
        }
        if (pick(0, 2) == 0) {
            cell(pattern, 1, line) = control(pick(1, 6), pick(0, 0x200), pick(2, 4));
        }
    }
    cell(pattern, 0, 0) = note(49, 1);
    place(song, std::move(pattern), 0);
    return song;
}

/// Two DrumSynths with random settings, which change while they play, for single drums too.
inline core::Project drum_synth_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto drums = [&] {
        return make_synth("DrumSynth",
                          {pick(64, 320), pick(0, 256), pick(1, 8), pick(0, 300), pick(0, 256),
                           pick(0, 256), pick(0, 256), pick(0, 300), pick(0, 200), pick(0, 300),
                           pick(0, 256), pick(0, 200), pick(0, 256), pick(0, 256), pick(0, 256)});
    };
    auto first = drums();
    auto second = drums();
    auto song = make_song({make_output({1, 2}), std::move(first), std::move(second)});
    song.bpm = 150;
    song.ticks_per_line = pick(2, 6);
    constexpr int tracks = 4;
    auto pattern = make_pattern(tracks, 48);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        for (std::uint32_t track = 0; track < tracks; ++track) {
            auto& event = cell(pattern, track, line);
            const int module = pick(1, 2);
            switch (pick(0, 7)) {
            case 0:
            case 1:
                event = note(pick(1, 120), module, pick(0, 129));
                break;
            case 2: // With a panning of its own.
                event = note(pick(1, 120), module);
                event.controller = 2;
                event.value = static_cast<std::uint16_t>(pick(0, 0x8000));
                break;
            case 3:
                event = control(pick(1, 15), pick(0, 0x8000), module);
                break;
            default:
                break;
            }
        }
    }
    cell(pattern, 0, 0) = note(49, 1);
    cell(pattern, 1, 0) = note(68, 2);
    place(song, std::move(pattern), 0);
    return song;
}

/// Three Filter Pros with random settings, LFOs included, which change while a Generator plays
/// through them.
inline core::Project filter_pro_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto filter = [&](int input) {
        return make_module("Filter Pro", 0x51,
                           {pick(16000, 32768), pick(0, 10), pick(100, 16000), pick(0, 2000),
                            pick(50, 150), pick(0, 1), pick(8000, 24000), pick(8000, 24000),
                            pick(0, 3), pick(100, 1000), pick(0, 3), pick(16000, 32768),
                            pick(1, 64), pick(0, 1) * pick(1, 16000), pick(0, 4), pick(0, 256),
                            pick(0, 6)},
                           {input});
    };
    auto synth = make_generator({128, pick(0, 3), 128, 4, 40, 1, 4});
    auto first = filter(1);
    auto second = filter(1);
    auto third = filter(2);
    auto song = make_song({make_output({3, 4}), std::move(synth), std::move(first),
                           std::move(second), std::move(third)});
    auto pattern = make_pattern(2, 32);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        if (pick(0, 2) == 0) {
            cell(pattern, 0, line) = note(pick(30, 90), pick(1, 3), pick(0, 129));
        }
        if (pick(0, 1) == 0) {
            cell(pattern, 1, line) = control(pick(1, 17), pick(0, 0x2000), pick(2, 4));
        }
    }
    cell(pattern, 0, 0) = note(49, 1);
    place(song, std::move(pattern), 0);
    return song;
}

/// Two Modulators with random settings, the second one working on the first, while their types
/// and other controllers change.
inline core::Project modulator_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto settings = [&](int type) {
        return std::vector<std::int32_t>{pick(100, 400), type, pick(0, 1), pick(0, 2), pick(0, 2)};
    };
    auto song = make_song({
        make_output({5}),
        make_generator({200, pick(0, 2), 100, 0, 60}),
        make_generator({160, pick(0, 3), 128, 20, 90}),
        make_synth("Kicker"),
        make_effect("Modulator", settings(pick(0, 10)), {1, 2}),
        // One of the phase types, so that every seed has a delay.
        make_effect("Modulator", settings(pick(1, 2)), {4, 3, 2}),
    });
    song.modules[0]->inputs = {5};
    song.bpm = 170;
    song.ticks_per_line = pick(1, 4);
    constexpr int tracks = 4;
    auto pattern = make_pattern(tracks, 48);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        for (std::uint32_t track = 0; track < tracks; ++track) {
            auto& event = cell(pattern, track, line);
            switch (pick(0, 7)) {
            case 0:
            case 1:
                event = note(pick(30, 90), pick(1, 3), pick(0, 129));
                break;
            case 2:
                event = control(1, pick(0, 0x8000), pick(4, 5)); // Volume.
                break;
            case 3:
                event = control(2, pick(0, 10), pick(4, 5)); // Type.
                break;
            case 4:
                event = control(pick(3, 5), pick(0, 2), pick(4, 5));
                break;
            default:
                break;
            }
        }
    }
    cell(pattern, 0, 0) = note(49, 1);
    cell(pattern, 1, 0) = note(61, 2);
    cell(pattern, 2, 0) = note(37, 3);
    place(song, std::move(pattern), 0);
    return song;
}

/// Two Pitch Shifters with random settings, one after the other, which notes and other controllers
/// change while a Generator plays through them.
inline core::Project pitch_shifter_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto shifter = [&](int input) {
        return make_effect("Pitch shifter",
                           {pick(100, 300), pick(0, 2) == 0 ? 600 : pick(300, 900), pick(50, 150),
                            pick(0, 1) * pick(0, 160), pick(0, 256), pick(0, 3), pick(0, 2)},
                           {input});
    };
    auto synth = make_generator({128, pick(0, 3), 128, 4, 40, 4, 4});
    auto first = shifter(1);
    auto second = shifter(2);
    auto song =
        make_song({make_output({3}), std::move(synth), std::move(first), std::move(second)});
    auto pattern = make_pattern(3, 32);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        if (pick(0, 1) == 0) {
            cell(pattern, 0, line) = note(pick(30, 90), 1, pick(0, 129));
        }
        if (pick(0, 2) == 0) {
            cell(pattern, 1, line) = note(pick(37, 85), pick(2, 3));
        }
        if (pick(0, 1) == 0) {
            const int number = pick(1, 7);
            const int value = number > 5 ? pick(0, 3) : pick(0, 0x8000);
            cell(pattern, 2, line) = control(number == 4 ? 5 : number, value, pick(2, 3));
        }
    }
    cell(pattern, 0, 0) = note(49, 1);
    place(song, std::move(pattern), 0);
    return song;
}

/// Two ADSRs with random settings: one shapes a Generator, the other moves the volume of a second
/// one by way of a Sound2Ctl. Notes and other controllers start, stop and change them.
inline core::Project adsr_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto envelope = [&](int mode, std::vector<int> inputs) {
        return make_effect("ADSR",
                           {32768, pick(0, 200), pick(0, 200), pick(0, 32768), pick(0, 300),
                            pick(0, 11), pick(0, 11), pick(0, 11), pick(0, 2), pick(0, 3) / 3,
                            pick(0, 1), pick(1, 2), pick(1, 2), mode, pick(0, 3)},
                           std::move(inputs));
    };
    auto shaped = make_generator({128, pick(0, 3), 128, 4, 200, 4, 4});
    auto shaper = envelope(pick(1, 2), {1});
    auto moved = make_generator({128, pick(0, 3), 128, 4, 200, 4, 4}, {5});
    auto mover = envelope(0, {});
    auto link = make_effect("Sound2Ctl", {pick(50, 400), 0, 1, 256, 0, 1, 0, 32768, 1}, {4});
    auto song = make_song({make_output({2, 3}), std::move(shaped), std::move(shaper),
                           std::move(moved), std::move(mover), std::move(link)});
    auto pattern = make_pattern(4, 32);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        for (std::uint32_t track = 0; track < 2; ++track) {
            const int kind = pick(0, 4);
            if (kind < 2) {
                cell(pattern, track, line) = note(pick(40, 80), pick(0, 1) == 0 ? 2 : 4);
            } else if (kind == 2) {
                cell(pattern, track, line) = note(core::NoteEvent::note_off, -1);
            }
        }
        if (pick(0, 2) == 0) {
            const int number = pick(1, 15);
            const int value = number > 5 ? pick(0, 2) : pick(0, number > 1 ? 0x400 : 0x8000);
            cell(pattern, 2, line) = control(number, value, pick(0, 1) == 0 ? 2 : 4);
        }
    }
    cell(pattern, 3, 0) = note(49, 1);
    cell(pattern, 3, 1) = note(56, 3);
    place(song, std::move(pattern), 0);
    return song;
}

/// Modules that send values over links to controllers. One has two such links to the same module.
inline core::Project controller_link_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    auto song = make_song({
        make_output({2, 3}),
        make_generator({128, 0, 128, 0, 60}),
        make_effect("Filter", {}, {1, 4, 5, 6}),
        make_effect("Echo", {}, {1, 7, 7}),
        make_module("Pitch2Ctl", 0x08, {pick(0, 1), 0, 30, 60, 0, 32768, 1}, {}),
        make_module("Velocity2Ctl", 0x08, {0, 0, 32768, 16384, 0}, {}),
        make_effect("Sound2Ctl", {pick(50, 400), 1, 1, 512, 128, pick(0, 1), 0, 32768, 1}, {1}),
        make_effect("MultiCtl", {0, 256, 32768, 16384, pick(0, 2) * 500, 150}, {4}),
    });
    song.modules[2]->input_targets = {0, 2, 3, pick(1, 3)};
    song.modules[3]->input_targets = {0, pick(1, 3), 2};
    song.modules[3]->input_ports = {0, 0, 1};
    song.modules[7]->input_targets = {1};
    song.ticks_per_line = pick(1, 4);
    auto pattern = make_pattern(3, 32);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        for (std::uint32_t track = 0; track < pattern.tracks; ++track) {
            if (pick(0, 2) == 0) {
                constexpr int players[]{1, 1, 4, 5};
                cell(pattern, track, line) =
                    note(pick(0, 4) == 0 ? 128 : pick(30, 90), players[pick(0, 3)], pick(0, 129));
            }
        }
    }
    place(song, std::move(pattern), 0);
    return song;
}

/// An FFT with a small buffer, whose settings change all the time. Its random settings are used
/// too.
inline core::Project fft_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    // Everything after the buffer and its overlap.
    const auto value = [&](int number) {
        switch (number) {
        case 5: // Feedback.
            return pick(0, 0x5000);
        case 6: // Noise reduction.
            return pick(0, 0x300);
        case 12: // Shift.
            return pick(0x3000, 0x5000);
        case 15: // High-pass.
            return pick(0, 0x1000);
        case 16: // Low-pass.
            return pick(0x2000, 0x8000);
        case 17:
            return pick(0x3000, 0x8000);
        default:
            return pick(0, 2) == 0 ? pick(0, 0x8000) : 0;
        }
    };
    std::vector<std::int32_t> settings{pick(0, 9), pick(0, 1), pick(0, 4), pick(0, 2)};
    for (int number = 5; number <= 17; ++number) {
        settings.push_back(number == 12 ? value(number) / 4 : value(number));
    }
    auto song = make_song({
        make_output({2}),
        make_generator({200, pick(0, 3), 160, pick(0, 40), pick(0, 40)}),
        make_effect("FFT", settings, {1}),
    });
    auto pattern = make_pattern(3, 48);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        if (pick(0, 3) == 0) {
            cell(pattern, 0, line) =
                pick(0, 3) == 0 ? note(core::NoteEvent::note_off, -1) : note(pick(35, 80), 1);
        }
        if (pick(0, 2) == 0) {
            const int number = pick(5, 17);
            cell(pattern, 1, line) = control(number, value(number), 2);
        }
        if (pick(0, 11) == 0) {
            constexpr std::array most{9, 1, 4, 2};
            const int number = pick(1, 4);
            cell(pattern, 2, line) =
                control(number, pick(0, most[static_cast<std::size_t>(number - 1)]), 2);
        }
    }
    cell(pattern, 0, 0) = note(49, 1);
    place(song, std::move(pattern), 0);
    return song;
}

/// A Pitch Detector that follows a Generator and plays another one, whose sound goes through a
/// Smooth. The settings of both change.
inline core::Project pitch_detector_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    auto song = make_song({
        make_output({4}),
        make_generator({200, pick(0, 3), 128, 0, 40}),
        make_effect("Pitch Detector",
                    {pick(0, 3), pick(20, 400), pick(0, 1), pick(0, 1), pick(0, 512),
                     pick(0, 2) * 1000, pick(0, 3), pick(0, 2), pick(0, 4), pick(0, 100),
                     pick(5, 40)},
                    {1}),
        make_generator({200, pick(0, 3), 128, pick(0, 40), pick(0, 40)}, {2}),
        make_effect(
            "Smooth",
            {pick(200, 20000), pick(200, 20000), pick(0, 1), pick(50, 200), pick(0, 1), pick(0, 1)},
            {3}),
    });
    auto pattern = make_pattern(3, 48);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        if (pick(0, 3) == 0) {
            cell(pattern, 0, line) =
                pick(0, 3) == 0 ? note(core::NoteEvent::note_off, -1) : note(pick(35, 80), 1);
        }
        if (pick(0, 5) == 0) {
            constexpr std::array most{3, 400, 4, 1, 0x8000, 0x4000, 3, 2, 4, 0x8000, 0x3000};
            const int number = pick(1, 11);
            cell(pattern, 1, line) =
                control(number, pick(0, most[static_cast<std::size_t>(number - 1)]), 2);
        }
        if (pick(0, 5) == 0) {
            const int number = pick(1, 6);
            const bool list = number == 3 || number > 4;
            cell(pattern, 2, line) = control(number, pick(0, list ? 1 : 0x8000), 4);
        }
    }
    cell(pattern, 0, 0) = note(57, 1);
    place(song, std::move(pattern), 0);
    return song;
}

/// Two loops with random settings that share a Delay, with a pair of Feedback modules in each.
/// Notes play into them, while other controllers and mutes change both.
inline core::Project feedback_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto feedback = [&](std::vector<int> inputs) {
        return make_effect("Feedback", {pick(2000, 5000), pick(0, 3) / 3}, std::move(inputs));
    };
    auto synth = make_generator({128, pick(0, 3), pick(0, 256), 4, 20, 4, 4});
    auto first = feedback({3});
    auto delay = make_effect("Delay", {256, pick(0, 128), pick(0, 128), 256, 256}, {1, 4, 6});
    auto second = feedback({2});
    auto third = feedback({3, 1});
    auto fourth = pick(0, 1) == 0 ? feedback({1, 5}) : feedback({5});
    auto song = make_song({make_output({3}), std::move(synth), std::move(first), std::move(delay),
                           std::move(second), std::move(third), std::move(fourth)});
    auto pattern = make_pattern(3, 32);
    constexpr std::array modules{2, 4, 5, 6};
    const auto any = [&] { return modules[static_cast<std::size_t>(pick(0, 3))]; };
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        if (pick(0, 1) == 0) {
            cell(pattern, 0, line) = note(pick(30, 90), 1, pick(0, 129));
        }
        if (pick(0, 1) == 0) {
            const int number = pick(1, 2);
            cell(pattern, 1, line) =
                control(number, number == 2 ? pick(0, 1) : pick(0, 0x4000), any());
        }
        if (pick(0, 3) == 0) {
            cell(pattern, 2, line) = {.module = static_cast<std::uint16_t>(any() + 1),
                                      .effect = static_cast<std::uint8_t>(pick(0x13, 0x14)),
                                      .value = 1};
        } else if (pick(0, 7) == 0) {
            cell(pattern, 2, line) = note(core::NoteEvent::stop_module, any());
        }
    }
    cell(pattern, 0, 0) = note(49, 1);
    place(song, std::move(pattern), 0);
    return song;
}

/// A Generator through an Echo and a Delay with the settings of later versions, and a second one
/// whose notes come from a MultiSynth by way of another Delay.
inline core::Project delay_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto delay = [&](int feedback, std::vector<int> inputs) {
        const int unit = pick(0, 9);
        // Lines can be long.
        const int time = unit == 4 ? pick(0, 2) : pick(0, 60);
        return make_effect("Delay",
                           {pick(0, 256), pick(100, 256), time, pick(0, 2) * time / 2,
                            pick(100, 256), 200, pick(0, 3) / 3, pick(0, 1), unit, pick(1, 3),
                            feedback, pick(0, 1), pick(0, 1)},
                           std::move(inputs));
    };
    auto synth = make_generator({128, pick(0, 3), 64, 4, 20, 4, 4});
    auto echo = make_effect("Echo",
                            {128, 128, pick(0, 200), pick(1, 60), 1, pick(0, 6), pick(0, 0x8000),
                             pick(0, 2), pick(100, 20000)},
                            {1});
    auto first = delay(pick(0, 28000), {2});
    auto notes = make_effect("MultiSynth", {}, {});
    auto second = delay(pick(0, 28000), {4});
    auto played = make_generator({100, 1, 200, 4, 20, 8, 4}, {5});
    auto song = make_song({make_output({3, 6}), std::move(synth), std::move(echo), std::move(first),
                           std::move(notes), std::move(second), std::move(played)});
    auto pattern = make_pattern(4, 32);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        for (std::uint32_t track = 0; track < 2; ++track) {
            if (const int kind = pick(0, 4); kind < 2) {
                cell(pattern, track, line) =
                    note(pick(30, 90), track == 0 ? 1 : 4, pick(0, 1) == 0 ? 0 : pick(1, 129));
            } else if (kind == 2) {
                cell(pattern, track, line) = note(core::NoteEvent::note_off, -1);
            }
        }
        if (pick(0, 1) == 0) {
            // Everything but the units, whose new values wait for the next preparation.
            constexpr std::array numbers{1, 2, 3, 4, 5, 8, 10, 11, 12, 13};
            const int number = numbers[static_cast<std::size_t>(pick(0, 9))];
            const int value = number == 10                 ? pick(1, 3)
                              : number == 8 || number > 11 ? pick(0, 1)
                              : number == 3 || number == 4 ? pick(0, 0x1000)
                                                           : pick(0, 0x7000);
            cell(pattern, 2, line) = control(number, value, pick(0, 1) == 0 ? 3 : 5);
        } else if (pick(0, 1) == 0) {
            const int number = pick(3, 9);
            cell(pattern, 2, line) = control(
                number, number == 5 || number == 6 || number == 8 ? pick(0, 2) : pick(0, 0x6000),
                2);
        }
    }
    cell(pattern, 0, 0) = note(49, 1);
    cell(pattern, 1, 0) = note(56, 4);
    cell(pattern, 3, 12).effect = 0x0F; // A new tempo.
    cell(pattern, 3, 12).value = 160;
    cell(pattern, 3, 28).note = core::NoteEvent::all_notes_off;
    place(song, std::move(pattern), 0);
    return song;
}

/// Everything that the engine plays, not only what can be compared.
/// A Generator through two Reverbs with the settings of later versions, which change while it
/// plays.
inline core::Project reverb_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto reverb = [&](std::vector<int> inputs) {
        return make_effect("Reverb",
                           {pick(0, 256), pick(20, 128), pick(0, 200), pick(0, 256), pick(0, 256),
                            0, pick(0, 3), pick(0, 2), pick(0, 128), pick(0, 1) * pick(0, 32768)},
                           std::move(inputs));
    };
    auto synth = make_generator({100, pick(0, 3), 64, 4, 20, 4, 4});
    auto first = reverb({1});
    auto second = reverb({2});
    auto song =
        make_song({make_output({3}), std::move(synth), std::move(first), std::move(second)});
    auto pattern = make_pattern(2, 24);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        if (const int kind = pick(0, 3); kind < 2) {
            cell(pattern, 0, line) =
                kind == 0 ? note(pick(30, 90), 1) : note(core::NoteEvent::note_off, -1);
        }
        const int number = pick(5, 12);
        if (number != 6 && number < 11) {
            cell(pattern, 1, line) = control(number,
                                             number == 7   ? pick(0, 3)
                                             : number == 8 ? pick(0, 2)
                                                           : pick(0, 0x8000),
                                             pick(2, 3));
        }
    }
    cell(pattern, 0, 0) = note(49, 1);
    place(song, std::move(pattern), 0);
    return song;
}

/// A Generator through two Filters with the settings of later versions, which change while it
/// plays.
inline core::Project filter_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto filter = [&](std::vector<int> inputs) {
        return make_effect("Filter",
                           {256, pick(200, 6000), pick(0, 1200), pick(0, 3), pick(4, 256),
                            pick(0, 3), 0, pick(100, 256), pick(1, 200), pick(0, 256), pick(0, 256),
                            pick(0, 1), pick(0, 3), pick(0, 6), pick(0, 4)},
                           std::move(inputs));
    };
    auto synth = make_generator({60, pick(0, 3), 64, 4, 20, 4, 4});
    auto first = filter({1});
    auto second = filter({2});
    auto song =
        make_song({make_output({3}), std::move(synth), std::move(first), std::move(second)});
    auto pattern = make_pattern(2, 24);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        if (const int kind = pick(0, 3); kind < 2) {
            cell(pattern, 0, line) =
                kind == 0 ? note(pick(30, 90), 1) : note(core::NoteEvent::note_off, -1);
        }
        const int number = pick(7, 16);
        if (number == 7) {
            cell(pattern, 1, line) = note(60, pick(2, 3)); // Starts the LFO again.
        } else if (number < 16) {
            const int highest = number == 12   ? 1
                                : number == 13 ? 3
                                : number == 14 ? 6
                                : number == 15 ? 4
                                               : 0x8000;
            cell(pattern, 1, line) =
                control(number, number == 9 ? pick(0, 0x1000) : pick(0, highest), pick(2, 3));
        }
    }
    cell(pattern, 0, 0) = note(49, 1);
    place(song, std::move(pattern), 0);
    return song;
}

/// A Generator through two Distortions of all types, whose settings change while it plays.
inline core::Project distortion_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto distortion = [&](std::vector<int> inputs) {
        return make_effect("Distortion",
                           {pick(60, 200), pick(0, 10), pick(0, 256), pick(4, 16),
                            pick(1000, 44100), pick(0, 1) * pick(0, 256)},
                           std::move(inputs));
    };
    auto synth = make_generator({100, pick(0, 3), 64, 4, 20, 4, 4});
    auto first = distortion({1});
    auto second = distortion({2});
    auto song =
        make_song({make_output({3}), std::move(synth), std::move(first), std::move(second)});
    auto pattern = make_pattern(2, 24);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        if (const int kind = pick(0, 3); kind < 2) {
            cell(pattern, 0, line) =
                kind == 0 ? note(pick(30, 90), 1) : note(core::NoteEvent::note_off, -1);
        }
        const int number = pick(1, 6);
        const int value = number == 2 ? pick(0, 10) : number == 4 ? pick(1, 16) : pick(0, 0x8000);
        cell(pattern, 1, line) = control(number, value, pick(2, 3));
    }
    cell(pattern, 0, 0) = note(49, 1);
    place(song, std::move(pattern), 0);
    return song;
}

/// A Generator through two LFOs, of which one gets its sound from the other, and a third one that
/// makes sound itself. All settings change while they play.
inline core::Project lfo_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto lfo = [&](int generates, std::vector<int> inputs) {
        const int unit = pick(0, 8);
        return make_effect("LFO",
                           {pick(100, 400), pick(0, 1), pick(100, 256),
                            unit < 3 ? pick(1, 1000) : pick(1, 60), pick(0, 7), pick(0, 256),
                            pick(0, 1), unit, pick(0, 256), generates, pick(50, 200), pick(0, 1),
                            pick(0, 3), pick(110, 150), pick(0, 512)},
                           std::move(inputs));
    };
    auto synth = make_generator({60, pick(0, 3), 64, 4, 20, 4, 4});
    auto first = lfo(0, {1});
    auto second = lfo(0, {2});
    auto third = lfo(1, {});
    auto song = make_song({make_output({3, 4}), std::move(synth), std::move(first),
                           std::move(second), std::move(third)});
    auto pattern = make_pattern(2, 24);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        if (pick(0, 1) == 0) {
            cell(pattern, 0, line) = note(pick(30, 90), pick(1, 4)); // Starts an LFO again.
        }
        constexpr std::array numeric{0, 1, 0, 0, 7, 0, 1, 8, 0, 1, 0, 1, 3, 256, 0};
        const int number = pick(1, 15);
        const int highest = numeric[static_cast<std::size_t>(number - 1)];
        cell(pattern, 1, line) =
            control(number, pick(0, highest != 0 ? highest : 0x8000), pick(2, 4));
        if (line % 7 == 6) {
            cell(pattern, 1, line) = effect(0x1F, pick(80, 200)); // Another tempo.
        }
    }
    cell(pattern, 0, 0) = note(49, 1);
    place(song, std::move(pattern), 0);
    return song;
}

/// Two Generators with random settings, the later ones included, of which one modulates the other.
inline core::Project later_generator_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto synth = [&](std::vector<int> inputs) {
        auto module = make_generator({pick(60, 256), pick(0, 8), pick(0, 256), pick(0, 1) * 9,
                                      pick(0, 60), pick(1, 6), pick(0, 1), 1,
                                      inputs.empty() ? 0 : pick(1, 256), pick(0, 1022)},
                                     std::move(inputs));
        core::ModuleData drawing;
        for (int i = 0; i < 32; ++i) {
            drawing.bytes.push_back(static_cast<std::byte>(pick(0, 255)));
        }
        module.data.push_back(std::move(drawing));
        module.data_slots = 1;
        return module;
    };
    auto song = make_song({make_output({1, 2}), synth({}), synth({1})});
    auto pattern = make_pattern(4, 32);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        for (std::uint32_t track = 0; track < 3; ++track) {
            auto& event = cell(pattern, track, line);
            if (const int kind = pick(0, 5); kind < 2) {
                event = note(pick(20, 90), pick(1, 2), pick(0, 129));
            } else if (kind == 2) {
                event = note(core::NoteEvent::note_off, -1);
            } else if (kind == 3) {
                event = control(2, pick(0, 8)); // For the note.
            }
        }
        if (pick(0, 1) == 0) {
            constexpr std::array numbers{1, 2, 3, 4, 5, 6, 9, 10};
            const int number = numbers[static_cast<std::size_t>(pick(0, 7))];
            const int value = number == 2                  ? pick(0, 8)
                              : number == 6                ? pick(1, 16)
                              : number == 4 || number == 5 ? pick(0, 0x1000)
                                                           : pick(0, 0x8000);
            cell(pattern, 3, line) = control(number, value, pick(1, 2));
        }
    }
    cell(pattern, 0, 0) = note(49, 2);
    place(song, std::move(pattern), 0);
    return song;
}

/// A Generator through two Loops with random settings, of which all but the longest length change
/// while they play. Notes start them again.
inline core::Project loop_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto loop = [&](std::vector<int> inputs) {
        const int unit = pick(0, 6);
        const int length = unit == 0 ? pick(0, 200) : unit < 5 ? pick(0, 3) : pick(0, 90);
        return make_effect(
            "Loop",
            {pick(60, 256), length, pick(0, 1), pick(0, 5), pick(0, 1), unit, 1, pick(0, 1)},
            std::move(inputs));
    };
    auto synth = make_generator({128, pick(0, 3), 64, 4, 20, 4, 4});
    auto first = loop({1});
    auto second = loop({2});
    auto song =
        make_song({make_output({3}), std::move(synth), std::move(first), std::move(second)});
    auto pattern = make_pattern(3, 32);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        if (const int kind = pick(0, 5); kind < 2) {
            cell(pattern, 0, line) = note(pick(30, 90), 1);
        } else if (kind == 2) {
            cell(pattern, 0, line) = note(core::NoteEvent::note_off, -1);
        }
        if (pick(0, 5) == 0) {
            cell(pattern, 1, line) = note(60, pick(2, 3));
        }
        if (pick(0, 2) == 0) {
            constexpr std::array numbers{1, 2, 3, 4, 5, 6, 8};
            constexpr std::array numeric{0, 0, 1, 5, 1, 6, 1};
            const auto place = static_cast<std::size_t>(pick(0, 6));
            const int highest = numeric[place];
            cell(pattern, 2, line) = control(numbers[place],
                                             pick(0, highest != 0          ? highest
                                                     : numbers[place] == 2 ? 200
                                                                           : 0x8000),
                                             pick(2, 3));
        } else if (line % 9 == 8) {
            cell(pattern, 2, line) = effect(0x1F, pick(80, 200)); // Another tempo.
        }
    }
    cell(pattern, 0, 0) = note(49, 1);
    place(song, std::move(pattern), 0);
    return song;
}

/// A Generator through two Flangers with random settings, which all change while they play. Notes
/// start their vibrato again.
inline core::Project flanger_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto flanger = [&](std::vector<int> inputs) {
        const int unit = pick(0, 6);
        return make_effect("Flanger",
                           {pick(0, 256), pick(60, 256), pick(0, 220), pick(8, 1000), pick(0, 256),
                            unit < 3 ? pick(0, 512) : pick(0, 8), pick(0, 256), pick(0, 1),
                            pick(0, 256), unit},
                           std::move(inputs));
    };
    auto synth = make_generator({128, pick(0, 3), 64, 4, 20, 4, 4});
    auto first = flanger({1});
    auto second = flanger({2});
    auto song =
        make_song({make_output({3}), std::move(synth), std::move(first), std::move(second)});
    auto pattern = make_pattern(3, 24);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        if (pick(0, 1) == 0) {
            cell(pattern, 0, line) = note(pick(30, 90), 1);
        }
        if (pick(0, 5) == 0) {
            cell(pattern, 1, line) = note(60, pick(2, 3));
        }
        const int number = pick(1, 10);
        const int highest = number == 8 ? 1 : number == 10 ? 6 : 0x8000;
        cell(pattern, 2, line) = control(number, pick(0, highest), pick(2, 3));
        if (line % 7 == 6) {
            cell(pattern, 2, line) = effect(0x1F, pick(80, 200)); // Another tempo.
        }
    }
    cell(pattern, 0, 0) = note(49, 1);
    place(song, std::move(pattern), 0);
    return song;
}

/// SpectraVoices with random harmonics of all types, more voices, and the largest wave in one song.
inline core::Project later_spectravoice_song(std::uint32_t seed) {
    std::mt19937 generator(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(generator() % static_cast<std::uint32_t>(high - low + 1));
    };
    const auto synth = [&](int resolution) {
        auto module =
            make_synth("SpectraVoice", {pick(40, 128), pick(0, 256), pick(0, 40), pick(0, 80),
                                        pick(1, 32), pick(0, 4), pick(0, 1), resolution});
        std::vector<Harmonic> harmonics(static_cast<std::size_t>(pick(1, 5)));
        for (auto& item : harmonics) {
            item = {pick(20, 9000), pick(0, 255), pick(0, 255), pick(0, 18)};
        }
        module.data = harmonic_data(harmonics);
        return module;
    };
    auto song = make_song({make_output({1, 2}), synth(seed == 1 ? 5 : 0), synth(1)});
    auto pattern = make_pattern(8, 24);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        cell(pattern, line % 8, line) = note(pick(20, 100), pick(1, 2), pick(30, 129));
        if (pick(0, 3) == 0) {
            cell(pattern, (line + 3) % 8, line) = note(core::NoteEvent::note_off, -1);
        }
        if (pick(0, 3) == 0) {
            cell(pattern, (line + 5) % 8, line) = control(pick(1, 4), pick(0, 0x8000), pick(1, 2));
        }
    }
    place(song, std::move(pattern), 0);
    return song;
}

/// Two Kickers with random settings, the sine and the options for old songs included, of which one
/// goes through a Vocal filter with its later settings. Everything changes while they play.
inline core::Project later_kicker_song(std::uint32_t seed) {
    std::mt19937 generator(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(generator() % static_cast<std::uint32_t>(high - low + 1));
    };
    const auto synth = [&] {
        auto module = make_synth("Kicker", {pick(40, 256), pick(0, 2), pick(0, 256), pick(0, 40),
                                            pick(0, 120), pick(0, 1024), pick(0, 1024), pick(1, 4),
                                            pick(0, 1)});
        module.data = {{0, {static_cast<std::byte>(pick(0, 3))}, std::nullopt, std::nullopt}};
        module.data_slots = 1;
        return module;
    };
    auto song = make_song({make_output({1, 3}), synth(), synth(),
                           make_effect("Vocal filter",
                                       {256, pick(0, 256), pick(0, 256), pick(1, 5), pick(0, 256),
                                        pick(0, 3), pick(0, 1), pick(0, 1024), pick(0, 32768),
                                        pick(0, 4), pick(0, 4), pick(0, 4), pick(0, 4), pick(0, 4)},
                                       {2})});
    auto pattern = make_pattern(5, 24);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        cell(pattern, line % 3, line) = note(pick(30, 100), pick(1, 2), pick(30, 129));
        if (pick(0, 3) == 0) {
            cell(pattern, (line + 1) % 3, line) = control(2, pick(0, 2)); // For the note.
        }
        if (const int number = pick(1, 9); pick(0, 2) == 0) {
            const int value = number == 2   ? pick(0, 2)
                              : number == 8 ? pick(1, 4)
                              : number == 9 ? pick(0, 1)
                                            : pick(0, 0x8000);
            cell(pattern, 3, line) = control(number, value, pick(1, 2));
        }
        const int number = pick(1, 14);
        const int value = number == 4    ? pick(1, 5)
                          : number == 6  ? pick(0, 3)
                          : number == 7  ? pick(0, 1)
                          : number >= 10 ? pick(0, 4)
                                         : pick(0, 0x8000);
        cell(pattern, 4, line) = control(number, value, 3);
    }
    place(song, std::move(pattern), 0);
    return song;
}

/// Samplers with the settings and envelopes of SunVox 2, and random changes.
inline core::Project later_sampler_song(std::uint32_t seed) {
    auto song = random_sampler_song(seed + 1000);
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto time = [&] { return pick(0, 1) == 0 ? pick(0, 32768) : pick(0, 1) * 32768; };
    for (std::size_t i = 1; i < song.modules.size(); ++i) {
        auto& module = *song.modules[i];
        module.controllers[2] = pick(0, 2);
        module.controllers[4] = pick(1, 32);
        // Those for recording are the 6th and the 8th.
        module.controllers.insert(module.controllers.end(),
                                  {4, pick(1, 400), 0, pick(0, 1), time(), time()});
        for (std::size_t block = 1; block < module.data.size(); block += 2) {
            module.data[block].bytes[14] |= static_cast<std::byte>(pick(0, 1) * 4);
        }
        module.data.push_back({0x101, std::vector<std::byte>(8), {}, {}});
        put(module.data.back().bytes, 5, pick(0, 1), 1);
        put(module.data.back().bytes, 6, pick(0, 1), 1);
        put(module.data[0].bytes, 252, 0x53414D50U, 4); // "PMAS".
        put(module.data[0].bytes, 256, 4, 4);
        if (i == 3) {
            continue; // It keeps its old envelopes.
        }
        for (std::uint32_t kind = 0; kind < 3; ++kind) {
            FineEnvelopeData envelope;
            envelope.flags = pick(0, 7);
            envelope.gain = pick(0, 100);
            envelope.velocity_influence = pick(0, 100);
            int tick = 0;
            for (int point = pick(1, 20); point > 0; --point) {
                envelope.points.emplace_back(tick, pick(0, 32768));
                tick += pick(1, 20);
            }
            const int last = static_cast<int>(envelope.points.size()) - 1;
            envelope.sustain = pick(0, last);
            envelope.loop_start = pick(0, last);
            envelope.loop_end = pick(envelope.loop_start, last);
            module.data.push_back({0x102 + kind, envelope_bytes(envelope), {}, {}});
        }
        module.data_slots = 0x105;
    }
    for (auto& event : std::get<core::Pattern>(song.patterns[0].content).events) {
        if (event == core::NoteEvent{} && pick(0, 3) == 0) {
            constexpr std::array numbers{3, 4, 5, 7, 9, 10, 11};
            const int number = numbers[static_cast<std::size_t>(pick(0, 6))];
            const int value = number == 3                  ? pick(0, 2)
                              : number == 5                ? pick(1, 32)
                              : number == 4 || number == 9 ? pick(0, 1)
                                                           : pick(0, 0x8000);
            event = control(number, value, pick(0, 3) == 0 ? -1 : pick(1, 3));
        }
    }
    return song;
}

/// The same with an effect inside each Sampler, which envelopes move.
inline core::Project sampler_effect_song(std::uint32_t seed) {
    auto song = later_sampler_song(seed);
    std::mt19937 random(seed + 77);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    constexpr std::array<std::string_view, 11> types{"Filter", "Amplifier", "Delay",  "Distortion",
                                                     "Echo",   "Flanger",   "Reverb", "Filter Pro",
                                                     "Smooth", "LFO",       "EQ"};
    for (std::size_t i = 1; i < song.modules.size(); ++i) {
        auto& module = *song.modules[i];
        std::vector<FineEnvelopeData> envelopes(4);
        for (auto& envelope : envelopes) {
            envelope.flags = pick(0, 7) | (&envelope == envelopes.data() ? 1 : 0);
            envelope.controller = pick(0, 8);
            envelope.gain = pick(0, 1) == 0 ? 100 : pick(0, 255);
            envelope.velocity_influence = pick(0, 100);
            int tick = 0;
            for (int point = pick(1, 6); point > 0; --point) {
                envelope.points.emplace_back(tick, pick(0, 32768));
                tick += pick(1, 12);
            }
            const int last = static_cast<int>(envelope.points.size()) - 1;
            envelope.sustain = pick(0, last);
            envelope.loop_start = pick(0, last);
            envelope.loop_end = pick(envelope.loop_start, last);
        }
        const auto type = types[(seed * 3 + i) % types.size()];
        add_effect(module.data, effect_file(type, {pick(0, 256), pick(0, 256)}), envelopes);
        module.data_slots = 0x10B;
    }
    return song;
}

/// Vorbis players with random settings, and changes of them.
inline core::Project vorbis_player_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    std::vector<core::Module> modules{make_output({1, 2})};
    for (int i = 0; i < 2; ++i) {
        auto module =
            make_synth("Vorbis player", {pick(50, 300), pick(0, 1), pick(-128, 128), pick(120, 150),
                                         pick(0, 1), pick(1, 4), pick(0, 1), pick(0, 1)});
        module.data = vorbis_data();
        module.data_slots = 1;
        modules.push_back(std::move(module));
    }
    auto song = make_song(std::move(modules));
    constexpr std::uint32_t lines = 32;
    auto pattern = make_pattern(4, lines);
    for (std::uint32_t line = 0; line < lines; ++line) {
        for (std::uint32_t track = 0; track < 4; ++track) {
            const int choice = pick(0, 9);
            if (choice < 3) {
                cell(pattern, track, line) = note(pick(50, 80), pick(1, 2));
            } else if (choice == 3) {
                cell(pattern, track, line) = control(pick(1, 8), pick(0, 0x8000), pick(1, 2));
            } else if (choice == 4) {
                cell(pattern, track, line).note = core::NoteEvent::note_off;
            }
        }
    }
    place(song, std::move(pattern), 0);
    return song;
}

/// FMX modules with random settings, which also modulate each other, and changes of them.
inline core::Project fmx_song(std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto pick = [&](int low, int high) {
        return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1));
    };
    const auto synth = [&](std::vector<std::int32_t> inputs) {
        std::vector<std::int32_t> values{pick(3000, 15000), pick(0, 256), pick(0, 6),
                                         pick(1, 8),        pick(0, 1),   pick(0, 5),
                                         pick(0, 2),        pick(0, 3),   pick(0, 32768)};
        // For each operator, in the order of the controllers.
        constexpr std::array<std::array<int, 2>, 21> ranges{
            {{0, 32768}, {0, 100},   {0, 200},  {0, 32768},    {0, 200},  {0, 11},   {0, 11},
             {0, 11},    {0, 2},     {0, 1},    {0, 256},      {0, 256},  {0, 256},  {0, 9},
             {0, 3000},  {0, 32768}, {0, 8000}, {4000, 12000}, {0, 3000}, {0, 3000}, {0, 11}}};
        for (const auto& [low, high] : ranges) {
            for (int op = 0; op < 5; ++op) {
                values.push_back(pick(low, high));
            }
        }
        for (const int most : {31, 15, 7, 3}) {
            values.push_back(pick(0, most));
        }
        values.push_back(pick(0, 2000));
        return make_module("FMX", 0x59, std::move(values), std::move(inputs));
    };
    auto first = synth({2});
    auto second = synth({});
    auto song = make_song({make_output({1, 2}), std::move(first), std::move(second)});
    constexpr std::uint32_t lines = 32;
    auto pattern = make_pattern(4, lines);
    for (std::uint32_t line = 0; line < lines; ++line) {
        for (std::uint32_t track = 0; track < 4; ++track) {
            const int choice = pick(0, 9);
            if (choice < 3) {
                cell(pattern, track, line) = note(pick(30, 80), pick(1, 2), pick(1, 129));
            } else if (choice < 5) {
                cell(pattern, track, line) = control(pick(1, 119), pick(0, 0x8000), pick(1, 2));
            } else if (choice == 5) {
                cell(pattern, track, line).note = core::NoteEvent::note_off;
            }
        }
    }
    place(song, std::move(pattern), 0);
    return song;
}

inline std::vector<NamedSong> all_songs() {
    auto songs = playback_songs();
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"detector" + std::to_string(seed), pitch_detector_song(seed)});
        songs.push_back({"fft" + std::to_string(seed), fft_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 6; ++seed) {
        songs.push_back({"links" + std::to_string(seed), controller_link_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"fmx" + std::to_string(seed), fmx_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 6; ++seed) {
        songs.push_back({"vorbis" + std::to_string(seed), vorbis_player_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"sampler" + std::to_string(seed), later_sampler_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"inside" + std::to_string(seed), sampler_effect_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 6; ++seed) {
        songs.push_back({"kicker" + std::to_string(seed), later_kicker_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 6; ++seed) {
        songs.push_back({"spectra" + std::to_string(seed), later_spectravoice_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"generator" + std::to_string(seed), later_generator_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"later" + std::to_string(seed), later_effects_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 6; ++seed) {
        songs.push_back({"commands" + std::to_string(seed), note_command_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 6; ++seed) {
        songs.push_back({"changing" + std::to_string(seed), changing_patterns_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"events" + std::to_string(seed), event_module_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"modules" + std::to_string(seed), later_modules_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"analog" + std::to_string(seed), analog_generator_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"shaper" + std::to_string(seed), waveshaper_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"drums" + std::to_string(seed), drum_synth_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"pro" + std::to_string(seed), filter_pro_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"modulator" + std::to_string(seed), modulator_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"shifter" + std::to_string(seed), pitch_shifter_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"adsr" + std::to_string(seed), adsr_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"feedback" + std::to_string(seed), feedback_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"delays" + std::to_string(seed), delay_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 6; ++seed) {
        songs.push_back({"rooms" + std::to_string(seed), reverb_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"filters" + std::to_string(seed), filter_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"lfos" + std::to_string(seed), lfo_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"distortions" + std::to_string(seed), distortion_song(seed)});
    }
    songs.push_back({"loop", effect_module_song("Loop", {256, 128, 1, 3},
                                                {{2, 0x1800},
                                                 {4, 7},
                                                 {1, 0x5000},
                                                 {2, 0x6000},
                                                 {1, 0},
                                                 {1, 0x8000},
                                                 {4, 64},
                                                 {2, 0x0800},
                                                 {3, 0},
                                                 {4, 1}})});
    songs.push_back({"flanger", effect_module_song("Flanger", {256, 128, 128, 200, 10, 8, 32, 0, 0},
                                                   {{5, 0x8000},
                                                    {4, 0x8000},
                                                    {7, 0x8000},
                                                    {8, 1},
                                                    {6, 0x4000},
                                                    {9, 0x1234},
                                                    {3, 0x8000},
                                                    {1, 0x2000},
                                                    {4, 0},
                                                    {2, 0x8000},
                                                    {5, 0x0100},
                                                    {6, 0}})});
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        songs.push_back({"loops" + std::to_string(seed), loop_song(seed)});
        songs.push_back({"flangers" + std::to_string(seed), flanger_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 8; ++seed) {
        songs.push_back({"inside" + std::to_string(seed), metamodule_song(seed)});
    }
    for (std::uint32_t seed = 1; seed <= 8; ++seed) {
        songs.push_back({"shared" + std::to_string(seed), supertrack_song(seed)});
    }
    return songs;
}

} // namespace tracker::tests
