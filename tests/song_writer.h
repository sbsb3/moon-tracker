#pragma once

#include "core/project.h"
#include "tests/sunvox_builder.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <string>
#include <utility>
#include <variant>
#include <vector>

/// Helpers that make small songs for playback tests.
namespace tracker::tests {

inline core::Project make_song(std::vector<core::Module> modules) {
    core::Project song;
    song.modules.assign(std::make_move_iterator(modules.begin()),
                        std::make_move_iterator(modules.end()));
    return song;
}

inline core::Module make_output(std::vector<std::int32_t> inputs) {
    core::Module module;
    module.name = "Output";
    module.flags = 0x43;
    module.inputs = std::move(inputs);
    return module;
}

inline core::Module make_module(const char* type, std::uint32_t kind,
                                std::vector<std::int32_t> controllers,
                                std::vector<std::int32_t> inputs) {
    core::Module module;
    module.name = type;
    module.type = type;
    module.flags = 0x41U | kind;
    module.controllers = std::move(controllers);
    module.inputs = std::move(inputs);
    return module;
}

inline core::Module make_synth(const char* type, std::vector<std::int32_t> controllers = {}) {
    return make_module(type, 0x08, std::move(controllers), {});
}

inline core::Module make_effect(const char* type, std::vector<std::int32_t> controllers,
                                std::vector<std::int32_t> inputs) {
    return make_module(type, 0x10, std::move(controllers), std::move(inputs));
}

/// Controllers: volume, waveform, panning, attack, release, polyphony, mode, sustain, modulation.
inline core::Module make_generator(std::vector<std::int32_t> controllers = {},
                                   std::vector<std::int32_t> inputs = {}) {
    return make_module("Generator", 0x08, std::move(controllers), std::move(inputs));
}

inline core::Pattern make_pattern(std::uint32_t tracks, std::uint32_t lines) {
    core::Pattern pattern;
    pattern.tracks = tracks;
    pattern.lines = lines;
    pattern.events.resize(std::size_t{tracks} * lines);
    pattern.icon.emplace(); // The archived loader treats a pattern without an icon as empty.
    return pattern;
}

inline core::NoteEvent& cell(core::Pattern& pattern, std::uint32_t track, std::uint32_t line) {
    return pattern.events.at(std::size_t{line} * pattern.tracks + track);
}

/// `module` is a slot number.
inline core::NoteEvent note(int note, int module, int velocity = 0) {
    core::NoteEvent event;
    event.note = static_cast<std::uint8_t>(note);
    event.velocity = static_cast<std::uint8_t>(velocity);
    event.module = static_cast<std::uint16_t>(module + 1);
    return event;
}

inline core::NoteEvent effect(int number, int value) {
    core::NoteEvent event;
    event.effect = static_cast<std::uint8_t>(number);
    event.value = static_cast<std::uint16_t>(value);
    return event;
}

/// Without a module, the change belongs to the track's note.
inline core::NoteEvent control(int number, int value, int module = -1) {
    core::NoteEvent event;
    event.controller = static_cast<std::uint8_t>(number);
    event.value = static_cast<std::uint16_t>(value);
    event.module = static_cast<std::uint16_t>(module + 1);
    return event;
}

inline void place(core::Project& song, core::Pattern pattern, std::int32_t line) {
    auto& slot = song.patterns.emplace_back();
    slot.content = std::move(pattern);
    slot.x = line;
}

/// On a supertrack, counted from the top of the timeline.
inline void place_in_row(core::Project& song, core::Pattern pattern, std::int32_t line,
                         std::int32_t row) {
    place(song, std::move(pattern), line);
    song.patterns.back().y = row * core::PatternSlot::supertrack_height;
}

inline void place_clone(core::Project& song, std::int32_t source, std::int32_t line) {
    auto& slot = song.patterns.emplace_back();
    slot.content = core::PatternClone{source};
    slot.flags = 1;
    slot.x = line;
}

/// Writes what the archived engine needs to play a song. Not a general exporter.
inline std::vector<std::byte> write_sunvox(const core::Project& song) {
    SunvoxBuilder b;
    b.chunk("SVOX").values("VERS", {1});
    b.values("BPM ", {song.bpm}).values("SPED", {song.ticks_per_line});
    if (song.flags != 0) {
        b.values("FLGS", {static_cast<std::int32_t>(song.flags)});
    }
    b.values("GVOL", {static_cast<std::int32_t>(song.global_volume)});
    for (const auto& slot : song.patterns) {
        if (const auto* clone = std::get_if<core::PatternClone>(&slot.content)) {
            b.values("PPAR", {clone->source});
        } else if (const auto* pattern = std::get_if<core::Pattern>(&slot.content)) {
            std::vector<std::byte> data;
            for (const auto& event : pattern->events) {
                for (const int value : {int{event.note}, int{event.velocity}, event.module & 0xFF,
                                        event.module >> 8, int{event.effect}, int{event.controller},
                                        event.value & 0xFF, event.value >> 8}) {
                    data.push_back(static_cast<std::byte>(value));
                }
            }
            b.chunk("PDTA", data);
            b.values("PCHN", {static_cast<std::int32_t>(pattern->tracks)});
            b.values("PLIN", {static_cast<std::int32_t>(pattern->lines)});
            if (pattern->appearance != 0) {
                b.values("PFLG", {static_cast<std::int32_t>(pattern->appearance)});
            }
            b.values("PYSZ", {32}).chunk("PICO", std::vector<std::byte>(32));
        }
        b.values("PFFF", {static_cast<std::int32_t>(slot.flags)});
        b.values("PXXX", {slot.x}).values("PYYY", {slot.y}).chunk("PEND");
    }
    for (const auto& module : song.modules) {
        if (module) {
            b.values("SFFF", {static_cast<std::int32_t>(module->flags)});
            // The archived loader always reads 32 bytes.
            auto name = module->name;
            name.resize(31);
            b.text("SNAM", name);
            if (!module->type.empty()) {
                b.text("STYP", module->type);
            }
            b.values("SFIN", {module->finetune}).values("SREL", {module->relative_note});
            if (!module->inputs.empty()) {
                std::vector<std::byte> links;
                for (const auto link : module->inputs) {
                    for (unsigned shift = 0; shift < 32; shift += 8) {
                        links.push_back(static_cast<std::byte>(
                            static_cast<std::uint32_t>(link) >> shift & 0xFFU));
                    }
                }
                b.chunk("SLNK", links);
            }
            for (const auto value : module->controllers) {
                b.values("CVAL", {value});
            }
            if (!module->data.empty()) {
                std::uint32_t slots = 0;
                for (const auto& data : module->data) {
                    slots = std::max(slots, data.index + 1);
                }
                b.values("CHNK", {static_cast<std::int32_t>(slots)});
                for (const auto& data : module->data) {
                    b.values("CHNM", {static_cast<std::int32_t>(data.index)});
                    b.chunk("CHDT", data.bytes);
                    b.values("CHFF", {static_cast<std::int32_t>(data.flags.value_or(0))});
                }
            }
        }
        b.chunk("SEND");
    }
    return b.file();
}

} // namespace tracker::tests
