#pragma once

#include "core/edit.h"
#include "core/project.h"
#include "editor/curves.h"
#include "editor/instrument.h"
#include "editor/make_metamodule.h"
#include "editor/merge.h"
#include "editor/module_tools.h"
#include "editor/recording.h"
#include "editor/song_stack.h"
#include "tests/metamodule_data.h"
#include "tests/song_writer.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace tracker::tests {

/// Makes one change to a song, of the kinds that an editor offers. Used to edit songs while they
/// play. The song keeps an output module and stays small.
inline void edit_randomly(core::Project& song, std::mt19937& random) {
    constexpr std::size_t max_modules = 24;
    constexpr std::size_t max_patterns = 64;
    const auto below = [&](std::size_t limit) {
        return limit == 0 ? std::size_t{0} : static_cast<std::size_t>(random() % limit);
    };
    const auto number = [&](std::size_t limit) { return static_cast<std::int32_t>(below(limit)); };
    if (song.modules.empty()) {
        song.modules.emplace_back();
    }
    if (!song.modules[0]) {
        song.modules[0] = make_output({});
    }
    auto& module = song.modules[below(song.modules.size())];
    core::PatternSlot* const slot =
        song.patterns.empty() ? nullptr : &song.patterns[below(song.patterns.size())];
    auto* const pattern = slot ? std::get_if<core::Pattern>(&slot->content) : nullptr;

    // Several slots, and perhaps some that are empty.
    const auto some = [&](std::size_t slots) {
        std::vector<std::size_t> chosen(1 + below(4));
        for (auto& chosen_slot : chosen) {
            chosen_slot = below(slots);
        }
        return chosen;
    };

    switch (below(26)) {
    case 0:
    case 1:
    case 2: // Most edits are of single cells.
        if (pattern && !pattern->events.empty()) {
            auto& event = pattern->events[below(pattern->events.size())];
            constexpr std::array commands{core::NoteEvent::note_off, core::NoteEvent::set_pitch,
                                          core::NoteEvent::previous_track,
                                          core::NoteEvent::stop_module};
            event = note(below(4) == 0 ? commands[below(commands.size())] : 30 + number(60),
                         number(song.modules.size()), number(130));
            if (event.note == core::NoteEvent::set_pitch) {
                event.value = static_cast<std::uint16_t>(below(0x7800));
            }
            if (below(3) == 0) {
                // Without those that stop the song or change the tempo: little would be heard.
                constexpr std::array effects{0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09,
                                             0x0A, 0x11, 0x12, 0x13, 0x14, 0x15, 0x19, 0x1A, 0x1C,
                                             0x1D, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27,
                                             0x28, 0x29, 0x31, 0x32, 0x34, 0x35, 0x38, 0x39, 0x3A,
                                             0x3B, 0x3C, 0x3D, 0x41, 0x4B, 0x5F};
                event.effect = static_cast<std::uint8_t>(effects[below(effects.size())]);
                event.value = static_cast<std::uint16_t>(below(0x1000));
                if (event.effect == 0x35 || below(8) == 0) { // For MIDI devices.
                    event.controller = static_cast<std::uint8_t>(0x80 + below(0x80));
                }
            }
        }
        break;
    case 3:
    case 4:
        if (module && !module->controllers.empty()) {
            module->controllers[below(module->controllers.size())] = number(256);
        }
        break;
    case 5: // Connect. This may close a loop, which the engine leaves out.
        if (module && module->inputs.size() < max_modules) {
            module->inputs.push_back(number(song.modules.size()));
            if (below(3) == 0) { // To one of its controllers.
                module->input_targets.resize(module->inputs.size());
                module->input_targets.back() = 1 + number(12);
            }
        }
        break;
    case 6: // Disconnect.
        if (module && module->inputs.size() > 1) {
            module->inputs.erase(module->inputs.begin() +
                                 static_cast<std::ptrdiff_t>(below(module->inputs.size())));
        }
        break;
    case 7:
        if (below(2) == 0) {
            // Often enough that most of the sound can be heard.
            for (auto& other : song.modules) {
                if (other) {
                    other->flags &= ~(core::Module::flag_solo | core::Module::flag_mute);
                }
            }
        } else if (module) {
            module->flags |= below(4) == 0 ? core::Module::flag_solo : core::Module::flag_mute;
        }
        break;
    case 8:
        if (song.modules.size() < max_modules) {
            constexpr std::array types{"Generator", "Kicker",       "FM",        "MultiSynth",
                                       "Glide",     "MultiCtl",     "Ctl2Note",  "Pitch2Ctl",
                                       "Sound2Ctl", "Velocity2Ctl", "MetaModule"};
            const auto type = below(types.size());
            song.modules.emplace_back(make_synth(types[type], {128, 0, 128}));
            if (type >= 3) {
                // It plays a module that is there, and its last controller chooses another one.
                auto& added = *song.modules.back();
                if (type == 10) {
                    // A song that plays itself, or only its Generator.
                    auto inner = make_song({make_output({1}), make_generator()});
                    auto notes = make_pattern(1, 4);
                    tests::cell(notes, 0, static_cast<std::uint32_t>(below(4))) =
                        note(40 + number(40), number(2));
                    place(inner, std::move(notes), 0);
                    added = make_metamodule(inner, {128, 1, number(5), 60 + number(200), 3, 90}, {},
                                            {{1, 1 + number(8)}});
                } else if (type >= 7) {
                    added.controllers.assign(type == 7 ? 7 : type == 8 ? 9 : 5, 100);
                    added.controllers.back() = 1 + number(8);
                } else if (type == 5) {
                    added.controllers = {0, 256};
                    added.data = {{0, std::vector<std::byte>(16 * 32), std::nullopt, std::nullopt}};
                    for (std::size_t i = 0; i < 16; ++i) {
                        added.data[0].bytes[i * 32 + 5] = std::byte{0x80};
                        added.data[0].bytes[i * 32 + 8] = static_cast<std::byte>(1 + below(8));
                    }
                } else {
                    added.controllers.clear();
                }
                const auto last = static_cast<std::int32_t>(song.modules.size() - 1);
                if (auto& receiver = song.modules[below(song.modules.size() - 1)]) {
                    receiver->inputs.push_back(last);
                }
            }
            song.modules[0]->inputs.push_back(static_cast<std::int32_t>(song.modules.size() - 1));
        } else if (const auto last = song.modules.size() - 1; last > 2) {
            song.modules.pop_back(); // Links to it stay, and lead nowhere.
        }
        break;
    case 9:
        if (slot) {
            slot->x = number(64);
            slot->y = (number(4) - 1) * core::PatternSlot::supertrack_height;
        }
        break;
    case 10:
        if (song.patterns.size() < max_patterns) {
            place(song, make_pattern(1 + static_cast<std::uint32_t>(below(6)), 16), number(64));
        } else {
            song.patterns.pop_back();
        }
        break;
    case 11: // Seldom the whole song, because that ends every note.
        if (pattern && below(4) != 0) {
            pattern->appearance ^= core::Pattern::flag_keep_notes;
        } else {
            song.flags ^= core::Project::flag_supertracks;
        }
        break;
    case 12: { // Several patterns at once.
        const auto slots = some(song.patterns.size());
        if (song.patterns.size() + slots.size() > max_patterns || below(4) == 0) {
            core::remove_patterns(song, slots);
        } else if (below(2) == 0) {
            core::paste_patterns(song, core::copy_patterns(song, slots), number(32), 0);
        } else {
            core::clone_patterns(song, slots, number(32), 0);
        }
        core::move_patterns(song, some(song.patterns.size()), number(16) - 8, 0);
        core::detach_clones(song, some(song.patterns.size()));
        break;
    }
    case 13: { // Several modules at once.
        const auto slots = some(song.modules.size());
        if (song.modules.size() + slots.size() > max_modules) {
            core::remove_modules(song, slots);
        } else if (below(2) == 0) {
            core::paste_modules(song, core::copy_modules(song, slots), number(100), 0);
        } else {
            core::duplicate_modules(song, slots, 0, number(100));
        }
        break;
    }
    case 14: // Seldom, because little is heard after it.
        if (below(4) == 0) {
            core::detach_modules(song, some(song.modules.size()));
        }
        // How modules look changes nothing in the sound.
        core::resize_modules(song, some(song.modules.size()), number(512) - 256);
        core::set_module_layer(song, some(song.modules.size()), number(8));
        core::set_module_color(song, some(song.modules.size()),
                               core::Color{static_cast<std::uint8_t>(below(256)), 0, 0});
        core::set_module_picture(song, some(song.modules.size()),
                                 below(3) == 0 ? std::nullopt
                                               : std::optional(static_cast<core::ModulePicture>(
                                                     below(core::module_picture_names.size()))));
        // Neither does what MIDI devices do.
        if (module) {
            module->midi_notes = {static_cast<core::MidiNotes::When>(below(3)),
                                  static_cast<std::uint8_t>(below(17))};
            module->midi_output = {below(2) == 0 ? "" : (below(2) == 0 ? "A" : "B"),
                                   static_cast<std::uint8_t>(1 + below(2)),
                                   static_cast<std::int16_t>(number(4) - 1),
                                   static_cast<std::int16_t>(number(4) - 1)};
            const auto controller = static_cast<std::uint8_t>(1 + below(8));
            editor::remove_midi_control(*module, controller);
            if (below(3) != 0) {
                editor::set_midi_control(*module,
                                         {controller, 0, static_cast<std::uint8_t>(below(120)), 0,
                                          static_cast<std::uint16_t>(below(0x8001))});
            }
        }
        break;
    case 15: // The tools of the pattern editor.
        if (pattern && pattern->lines > 1) {
            const core::Block block{static_cast<std::uint32_t>(below(pattern->tracks)),
                                    static_cast<std::uint32_t>(below(pattern->lines)),
                                    static_cast<std::uint32_t>(1 + below(4)),
                                    static_cast<std::uint32_t>(1 + below(16))};
            core::Columns columns(static_cast<core::Field>(below(core::field_count)));
            if (below(2) == 0) {
                columns = core::Columns::all();
            }
            const core::Transition transition{
                .curve = static_cast<core::Curve>(below(4)),
                .ping_pong = below(2) == 0,
                .step = static_cast<std::uint32_t>(below(4)),
                .repeats = static_cast<std::uint32_t>(below(4)),
                .noise = static_cast<double>(below(3)) / 10,
                .seed = static_cast<std::uint32_t>(random()),
            };
            switch (below(11)) {
            case 0:
                core::shift_block(*pattern, block, columns, number(8) - 4);
                break;
            case 1:
                core::reverse_block(*pattern, block, columns);
                break;
            case 2:
                core::place_evenly(*pattern, block);
                break;
            case 3:
                core::interpolate(*pattern, block, columns, transition);
                break;
            case 4:
                core::apply_envelope(*pattern, block, columns, transition,
                                     static_cast<double>(below(3)), static_cast<double>(below(3)));
                break;
            case 5:
                core::paste_and_mix(*pattern, block.track, block.line,
                                    core::copy_block(*pattern, {0, 0, 4, 16}, columns));
                break;
            case 6:
                core::set_effect(*pattern, block, 0x41, 0, below(2) == 0);
                break;
            case 7:
                core::transpose_block(*pattern, block, number(24) - 12);
                break;
            case 8:
                if (pattern->lines > 8) {
                    core::shrink_pattern(*pattern);
                } else {
                    core::expand_pattern(*pattern);
                }
                break;
            case 9: {
                const std::array controls{core::Control{static_cast<std::uint8_t>(1 + below(12)),
                                                        static_cast<std::uint16_t>(below(0x8001))},
                                          core::Control{static_cast<std::uint8_t>(1 + below(12)),
                                                        static_cast<std::uint16_t>(below(0x101))}};
                const auto target = below(song.modules.size());
                core::write_control(*pattern, block.track, block.line, target, controls[0]);
                core::write_controls(*pattern, block.track, block.line, target, controls);
                break;
            }
            default:
                if (song.patterns.size() < max_patterns / 2) {
                    core::slice_pattern(song, below(song.patterns.size()), block.line);
                }
                break;
            }
        }
        break;
    case 16: // Seldom, because MetaModules replace all others in the end.
        if (below(3) == 0) {
            static_cast<void>(editor::make_metamodule(song, some(song.modules.size())));
        }
        break;
    case 17: { // On the timeline.
        const auto slots = some(song.patterns.size());
        switch (below(6)) {
        case 0:
            core::set_pattern_flag(song, slots, core::PatternSlot::flag_mute, below(3) == 0);
            break;
        case 1: // Seldom, because it silences all the others.
            core::set_pattern_flag(song, slots, core::PatternSlot::flag_solo, below(4) == 0);
            break;
        case 2:
            song.restart_line = number(80) - 8;
            break;
        case 3:
            if (song.patterns.size() < max_patterns / 2) {
                core::slice_patterns(song, slots, number(64));
            }
            break;
        default:
            core::unmute_patterns(song);
            break;
        }
        break;
    }
    case 18: // What somebody has played meanwhile.
        if (song.patterns.size() < max_patterns / 2) {
            using engine::Performed;
            std::vector<Performed> events(1 + below(12));
            for (std::size_t i = 0; i < events.size(); ++i) {
                auto& event = events[i];
                event.type = static_cast<Performed::Type>(below(3));
                event.number = static_cast<std::uint8_t>(
                    event.type == Performed::Type::controller ? 1 + below(8) : 30 + below(60));
                event.value = static_cast<std::uint16_t>(below(257));
                event.module = static_cast<std::uint32_t>(below(song.modules.size()));
                event.note = below(3);
                event.position = {static_cast<std::int64_t>(i * 2 + below(3)),
                                  static_cast<std::uint32_t>(below(65536))};
            }
            const auto options = static_cast<unsigned>(below(8));
            editor::add_recording(song, events, 32, song.ticks_per_line, 0,
                                  {(options & 1U) != 0, (options & 2U) != 0, (options & 4U) != 0},
                                  0);
        }
        break;
    case 19: // Another song.
        if (song.patterns.size() < max_patterns / 2 && song.modules.size() + 3 < max_modules) {
            auto other = make_song({make_output({1}), make_generator()});
            auto notes = make_pattern(2, 8);
            tests::cell(notes, 0, static_cast<std::uint32_t>(below(8))) = note(40 + number(40), 1);
            tests::cell(notes, 1, 0) = note(40, 7); // Such a module doesn't exist.
            place(other, std::move(notes), number(8));
            place_clone(other, 0, 16);
            static_cast<void>(editor::merge_project(song, other, number(32)));
        }
        break;
    case 20: // The curve of a module. Two are tried, since few have one.
        for (auto* target : {&module, &song.modules[below(song.modules.size())]}) {
            const auto curves =
                *target ? editor::curves_of((*target)->type) : std::span<const editor::CurveInfo>{};
            if (curves.empty()) {
                continue;
            }
            const auto& info = curves[below(curves.size())];
            auto values = editor::read_curve(**target, info);
            const auto level = [&] {
                return info.min + number(static_cast<std::size_t>(info.max - info.min) + 1);
            };
            editor::draw_line(values, info, below(info.points), level(), below(info.points),
                              level());
            if (below(3) == 0) {
                editor::edit_curve(values, info, static_cast<editor::CurveEdit>(below(3)));
            }
            editor::write_curve(**target, info, values);
            break;
        }
        break;
    case 21: // What belongs to all samples of a Sampler.
        for (auto* target : {&module, &song.modules[below(song.modules.size())]}) {
            if (!*target || (*target)->type != editor::sampler_type) {
                continue;
            }
            const auto kind = static_cast<editor::EnvelopeKind>(below(2));
            auto envelope = editor::read_envelope(**target, kind);
            static_cast<void>(editor::insert_point(envelope, {number(200), number(65)}));
            editor::move_point(envelope, below(envelope.points.size()), {number(600), number(65)});
            if (below(3) == 0) {
                editor::remove_point(envelope, below(envelope.points.size()));
            }
            editor::set_loop_start(envelope, below(envelope.points.size()));
            editor::set_loop_end(envelope, below(envelope.points.size()));
            envelope.sustain = below(envelope.points.size());
            envelope.on = below(4) != 0;
            envelope.sustained = below(2) == 0;
            envelope.looped = below(2) == 0;
            editor::write_envelope(**target, kind, envelope);
            auto settings = editor::read_instrument_settings(**target);
            settings.fadeout = number(5000);
            settings.vibrato_type = number(4);
            settings.vibrato_depth = number(256);
            settings.vibrato_rate = number(256);
            settings.vibrato_sweep = number(256);
            editor::write_instrument_settings(**target, settings);
            if (below(3) == 0) { // An envelope of SunVox 2, which can have any content.
                const auto index = static_cast<std::uint32_t>(0x102 + below(3));
                std::erase_if((*target)->data,
                              [&](const core::ModuleData& data) { return data.index == index; });
                core::ModuleData block{index, std::vector<std::byte>(20 + below(20) * 4), {}, {}};
                for (auto& byte : block.bytes) {
                    byte = static_cast<std::byte>(below(256));
                }
                block.bytes[9] = std::byte{0}; // Or there would never be few enough points.
                (*target)->data.push_back(std::move(block));
                (*target)->data_slots = std::max((*target)->data_slots, index + 1);
            }
            const auto first = below(editor::instrument_notes);
            editor::use_for_notes(**target, below(4), first,
                                  first + below(editor::instrument_notes - first));
            break;
        }
        break;
    case 22: // The harmonics of a SpectraVoice.
        for (auto* target : {&module, &song.modules[below(song.modules.size())]}) {
            if (!*target || (*target)->type != editor::spectravoice_type) {
                continue;
            }
            auto harmonics = editor::read_harmonics(**target);
            const auto chosen = below(harmonics.size());
            if (below(2) == 0) {
                static_cast<void>(
                    editor::add_harmonic(harmonics, number(22051), number(256), chosen));
            } else {
                harmonics[chosen] = {number(22051), number(256), number(256), number(19)};
            }
            editor::write_harmonics(**target, harmonics);
            break;
        }
        break;
    case 23: // A song inside a module, and perhaps one inside that.
        for (std::size_t i = 0; i < song.modules.size(); ++i) {
            if (editor::SongStack stack; stack.open(song, i).empty()) {
                auto inner = *stack.song();
                edit_randomly(inner, random);
                static_cast<void>(stack.store(song, std::move(inner)));
                break;
            }
        }
        break;
    case 24: // A loop with a pair of Feedback modules. Other edits take it apart.
        if (const auto target = below(song.modules.size());
            target != 0 && song.modules[target] && song.modules.size() + 2 < max_modules) {
            const auto last = static_cast<int>(song.modules.size());
            song.modules.emplace_back(
                make_effect("Feedback", {number(10001), number(2)}, {static_cast<int>(target)}));
            song.modules.emplace_back(make_effect("Feedback", {number(10001), number(2)}, {last}));
            core::connect(song, static_cast<std::size_t>(last) + 1, below(2) == 0 ? target : 0);
        }
        break;
    default:
        song.bpm = 60 + number(200);
        song.global_volume = static_cast<std::uint32_t>(40 + below(60));
        song.grid_beat = static_cast<std::uint32_t>(1 + below(8));
        song.grid_bar = static_cast<std::uint32_t>(below(8));
        song.sync = static_cast<std::uint32_t>(below(64));
        song.whole_tick_delays = below(2) == 0;
        break;
    }
}

} // namespace tracker::tests
