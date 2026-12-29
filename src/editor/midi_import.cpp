#include "editor/midi_import.h"

#include "core/edit.h"
#include "editor/midi_drums.h"
#include "editor/module_types.h"
#include "editor/recording.h"
#include "formats/json.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace tracker::editor {

namespace {

using engine::Performed;
using formats::MidiEvent;

/// Times are counted in the steps of the delay effects, 32 in a line.
constexpr std::int64_t steps = 32;
constexpr std::int64_t lines_per_quarter = 4;
constexpr std::int32_t ticks_per_line = 6; ///< So that a quarter is a beat.
constexpr std::uint8_t bpm_effect = 0x1F;

/// Limits on hostile files.
constexpr std::size_t max_parts = 128;
constexpr std::size_t max_patterns = 8192;
constexpr std::size_t max_cells = std::size_t{1} << 24U;
constexpr int max_notes_on_line = 128; ///< Of one part.

enum Control : std::uint8_t {
    volume = 7,
    panning = 10,
    expression = 11,
    sustain_pedal = 64,
    all_sound_off = 120,
    reset_controllers = 121,
    all_notes_off = 123, ///< So do the mode messages after it.
};

/// Something that a part plays, with its place in the song.
struct Note {
    std::int64_t start = 0;
    std::int64_t end = 0;
    std::uint8_t key = 0;
    std::uint8_t velocity = 0;
};

/// The volume or panning of a channel.
struct Change {
    std::int64_t time = 0;
    bool pans = false;
    float value = 0; ///< Volume as a factor, or panning from 0 to 1.
};

/// The notes of one channel on one track.
struct Part {
    std::size_t track = 0;
    std::uint8_t channel = 0;
    std::vector<Note> notes;
};

struct Channel {
    std::vector<std::pair<std::size_t, const MidiEvent*>> events; ///< By time, with their track.
    std::vector<Change> changes;
};

/// Something that goes into a pattern, for one line or more.
struct Item {
    std::int64_t start = 0;
    std::int64_t end = 0;
    Performed event;
};

/// Text from a file as UTF-8, without anything that can't be shown.
std::string clean_text(const std::string& text) {
    constexpr std::size_t longest = 48;
    const bool utf8 = formats::is_utf8(text);
    std::string result;
    for (const char c : text) {
        const auto code = static_cast<unsigned char>(c);
        if (code < 0x20 || code == 0x7F) {
            continue;
        }
        if (result.size() >= longest && (!utf8 || (code & 0xC0U) != 0x80U)) {
            break; // Not in the middle of a character.
        }
        if (code < 0x80 || utf8) {
            result.push_back(c);
        } else { // Most likely Latin-1.
            result.push_back(static_cast<char>(0xC0U | code >> 6U));
            result.push_back(static_cast<char>(0x80U | (code & 0x3FU)));
        }
    }
    const auto first = result.find_first_not_of(' ');
    return first == std::string::npos
               ? std::string()
               : result.substr(first, result.find_last_not_of(' ') + 1 - first);
}

class MidiImporter {
public:
    explicit MidiImporter(const formats::MidiFile& file) : file_(file) {}

    formats::ImportResult<core::Project> run() {
        find_channels();
        for (std::uint8_t channel = 0; channel < channels_.size(); ++channel) {
            play_channel(channel);
        }
        if (parts_.empty()) {
            return {std::nullopt, "the MIDI file has no notes", issues_.take()};
        }
        std::ranges::stable_sort(parts_, {}, &Part::track);
        make_song();
        report();
        return {std::move(song_), {}, issues_.take()};
    }

private:
    [[nodiscard]] std::int64_t step_of(std::uint64_t time) const {
        // Files hold at most 2^22 events, less than 2^28 ticks apart.
        const std::uint64_t unit = file_.ticks_per_quarter;
        return static_cast<std::int64_t>((time * (steps * lines_per_quarter) + unit / 2) / unit);
    }

    void find_channels() {
        for (std::size_t track = 0; track < file_.tracks.size(); ++track) {
            for (const auto& event : file_.tracks[track].events) {
                channels_[event.channel & 0x0FU].events.emplace_back(track, &event);
            }
        }
        for (auto& channel : channels_) {
            std::ranges::stable_sort(channel.events, {},
                                     [](const auto& event) { return event.second->time; });
        }
    }

    /// Finds the notes and changes of a channel. Tracks share its pedal and controllers, but the
    /// same key can sound on each.
    void play_channel(std::uint8_t number) {
        struct Held {
            Part* part = nullptr;
            std::size_t note = 0;
            bool pressed = true;
        };
        auto& channel = channels_[number];
        std::map<std::size_t, Part> parts;
        std::map<std::pair<std::size_t, std::uint8_t>, Held> held; // By track and key.
        bool pedal = false;
        float level = 1.0F;
        float expressed = 1.0F;
        const auto finish = [](const Held& note, std::int64_t time) {
            note.part->notes[note.note].end = time;
        };
        const auto finish_all = [&](std::int64_t time, bool pressed_too) {
            std::erase_if(held, [&](const auto& entry) {
                const bool ends = pressed_too || !entry.second.pressed;
                if (ends) {
                    finish(entry.second, time);
                }
                return ends;
            });
        };
        const auto change_volume = [&](std::int64_t time) {
            channel.changes.push_back({time, false, level * expressed});
        };
        for (const auto& [track, event] : channel.events) {
            const auto time = step_of(event->time);
            const auto key = std::pair(track, event->first);
            if (event->type == MidiEvent::note_on && event->second != 0) {
                if (const auto old = held.find(key); old != held.end()) {
                    finish(old->second, time);
                }
                auto& part = parts[track];
                part.notes.push_back({time, time, event->first, event->second});
                held.insert_or_assign(key, Held{&part, part.notes.size() - 1, true});
            } else if (event->type == MidiEvent::note_on || event->type == MidiEvent::note_off) {
                if (const auto old = held.find(key); old != held.end()) {
                    old->second.pressed = false;
                    if (!pedal) {
                        finish(old->second, time);
                        held.erase(old);
                    }
                }
            } else if (event->type == MidiEvent::control_change) {
                const float value = static_cast<float>(event->second);
                switch (event->first) {
                case volume: // 100 is what devices begin with. Its square is the usual curve.
                    level = value * value / (100.0F * 100.0F);
                    change_volume(time);
                    break;
                case expression:
                    expressed = value * value / (127.0F * 127.0F);
                    change_volume(time);
                    break;
                case panning:
                    channel.changes.push_back(
                        {time, true,
                         value <= 64 ? value / 128.0F : 0.5F + (value - 64.0F) / 126.0F});
                    break;
                case sustain_pedal:
                    pedal = event->second >= 64;
                    if (!pedal) {
                        finish_all(time, false);
                    }
                    break;
                case reset_controllers:
                    expressed = 1.0F;
                    change_volume(time);
                    pedal = false;
                    finish_all(time, false);
                    break;
                default:
                    if (event->first == all_sound_off || event->first >= all_notes_off) {
                        finish_all(time, true);
                    }
                    break;
                }
            } else if (event->type == MidiEvent::pitch_bend) {
                // 0x2000 is the middle, where it does nothing.
                bends_ += event->first != 0 || event->second != 0x40 ? 1 : 0;
            } else if (event->type == MidiEvent::program_change) {
                ++programs_;
            }
        }
        finish_all(step_of(file_.length), true);
        for (auto& [track, part] : parts) {
            if (parts_.size() == max_parts) {
                left_out_ += part.notes.size();
                continue;
            }
            part.track = track;
            part.channel = number;
            parts_.push_back(std::move(part));
        }
    }

    void make_song() {
        song_ = make_project();
        song_.patterns.clear();
        song_.modules.resize(1);
        song_.modules[0]->inputs.clear();
        song_.modules[0]->input_ports.clear();
        song_.ticks_per_line = ticks_per_line;
        // The first track names the song, unless it is an instrument's.
        if (parts_.front().track != 0) {
            song_.name = clean_text(file_.tracks.front().name);
        }
        set_grid();
        const auto first_row = set_tempo() ? 1 : 0;
        std::map<std::size_t, std::size_t> channels_of_track;
        for (const auto& part : parts_) {
            ++channels_of_track[part.track];
        }
        for (std::size_t i = 0; i < parts_.size(); ++i) {
            const auto& part = parts_[i];
            auto name = clean_text(file_.tracks[part.track].name);
            if (name.empty()) {
                name = std::format("Channel {}", part.channel + 1);
            } else if (channels_of_track[part.track] > 1) {
                name += std::format(" {}", part.channel + 1);
            }
            add_part(i, name, static_cast<std::int32_t>(i) + first_row);
        }
    }

    void set_grid() {
        const auto signature = file_.time_signature.value_or(formats::MidiTimeSignature{});
        constexpr std::uint32_t whole = lines_per_quarter * 4;
        if (signature.unit_power > 4 || signature.beats == 0 ||
            signature.beats > core::Project::max_grid) {
            return;
        }
        song_.grid_beat = whole >> signature.unit_power;
        song_.grid_bar = signature.beats;
        // Patterns of four bars, unless these are very long.
        if (const auto bar = song_.grid_beat * song_.grid_bar; bar <= 32) {
            pattern_lines_ = std::int64_t{bar} * 4;
        }
    }

    /// The first tempo is the song's, and later ones become effects. True if there are any.
    bool set_tempo() {
        std::map<std::int64_t, std::int32_t> tempos; // The last one on each line.
        tempos[0] = 120;
        bool rounded = false;
        for (const auto& tempo : file_.tempos) {
            const double exact = 60'000'000.0 / tempo.microseconds;
            const auto bpm = static_cast<std::int32_t>(std::clamp(std::round(exact), 1.0, 65535.0));
            // Files keep whole microseconds, so 140 BPM is never exact either.
            rounded = rounded || std::abs(exact - bpm) > 0.01;
            tempos[(step_of(tempo.time) + steps / 2) / steps] = bpm;
        }
        if (rounded) {
            issues_.add(formats::IssueKind::unsupported, "The tempo is rounded to whole BPM", 0);
        }
        song_.bpm = tempos[0];
        auto bpm = song_.bpm;
        core::Pattern* pattern = nullptr;
        std::int64_t start = 0;
        for (const auto& [line, value] : tempos) {
            if (value == bpm) {
                continue;
            }
            bpm = value;
            if (pattern == nullptr || line >= start + pattern_lines_) {
                start = line / pattern_lines_ * pattern_lines_;
                pattern = add_tempo_pattern(start);
                if (pattern == nullptr) {
                    issues_.add(formats::IssueKind::unsupported,
                                "Some changes of the tempo are left out", 0);
                    break;
                }
            }
            auto* const cell = core::cell(*pattern, 0, static_cast<std::uint32_t>(line - start));
            cell->effect = bpm_effect;
            cell->value = static_cast<std::uint16_t>(value);
        }
        return !song_.patterns.empty();
    }

    core::Pattern* add_tempo_pattern(std::int64_t start) {
        if (song_.patterns.size() >= max_patterns / 2 || start > core::EditLimits::position) {
            return nullptr;
        }
        auto pattern = core::make_pattern(1, static_cast<std::uint32_t>(pattern_lines_));
        pattern.name = "Tempo";
        pattern.icon = core::make_icon(0);
        const auto slot =
            core::add_pattern(song_, std::move(pattern), static_cast<std::int32_t>(start), 0);
        return slot ? core::pattern_for_slot(song_, *slot) : nullptr;
    }

    void add_part(std::size_t index, const std::string& name, std::int32_t row) {
        const auto& part = parts_[index];
        const bool drums = part.channel == drum_channel;
        const auto* const type = find_module_type(drums ? drum_type : "Generator");
        if (type == nullptr) {
            left_out_ += part.notes.size();
            return;
        }
        auto module = make_module(*type);
        module.name = name;
        // In columns to the left of the output.
        constexpr std::size_t column = 8;
        const auto in_column =
            static_cast<std::int32_t>(std::min(column, parts_.size() - index / column * column));
        module.x = song_.modules[0]->x - 192 - static_cast<std::int32_t>(index / column) * 160;
        module.y = song_.modules[0]->y - (in_column - 1) * 48 +
                   static_cast<std::int32_t>(index % column) * 96;
        const auto items = make_items(part, *type, module);
        const auto slot = core::add_module(song_, std::move(module));
        if (!slot) {
            left_out_ += part.notes.size();
            return;
        }
        core::connect(song_, *slot, 0);
        add_patterns(items, *slot, name, row, static_cast<std::uint32_t>(index + 1));
    }

    /// Everything that a part plays, by time. What a controller is at the first note goes into the
    /// module.
    std::vector<Item> make_items(const Part& part, const ModuleType& type, core::Module& module) {
        const bool drums = part.channel == drum_channel;
        std::vector<Item> items;
        modules::NoteId id = 0;
        std::int64_t line = -1;
        int on_line = 0;
        for (const auto& note : part.notes) {
            on_line = note.start / steps == line ? on_line + 1 : 1;
            line = note.start / steps;
            if (on_line > max_notes_on_line || line >= core::EditLimits::position) {
                ++left_out_;
                continue;
            }
            Item item{note.start, std::max(note.end, note.start + 1), {}};
            item.event.number =
                drums ? static_cast<std::uint8_t>(drum_kit * 12 + drum_for_key(note.key))
                      : std::min<std::uint8_t>(note.key, 126);
            item.event.value =
                static_cast<std::uint16_t>(note.velocity * modules::max_velocity / 127);
            item.event.note = ++id;
            items.push_back(item);
        }
        const auto first = part.notes.front().start;
        for (const bool pans : {false, true}) {
            const auto info = std::ranges::find(type.controllers, pans ? "panning" : "volume",
                                                &modules::ControllerInfo::id);
            if (info == type.controllers.end()) {
                continue;
            }
            const auto automation = [&](float value) {
                const float part_of_range = pans ? value
                                                 : value * static_cast<float>(info->initial) /
                                                       static_cast<float>(info->max);
                return static_cast<std::uint16_t>(
                    std::lround(std::clamp(part_of_range, 0.0F, 1.0F) * modules::automation_max));
            };
            auto current = automation(pans ? 0.5F : 1.0F);
            for (const auto& change : channels_[part.channel].changes) {
                const auto value = change.pans == pans ? automation(change.value) : current;
                if (value == current) {
                    continue;
                }
                current = value;
                if (change.time <= first) {
                    set_controller(module, type, *info, info->from_automation(value));
                    continue;
                }
                const auto start = change.time / steps * steps;
                if (start / steps >= core::EditLimits::position) {
                    break;
                }
                Item item{start, start + 1, {}};
                item.event.type = Performed::Type::controller;
                item.event.number = info->sunvox_number;
                item.event.value = value;
                items.push_back(item);
            }
        }
        std::ranges::stable_sort(items, {}, &Item::start);
        return items;
    }

    /// Cuts what a part plays into patterns, where no note sounds.
    void add_patterns(const std::vector<Item>& items, std::size_t module, const std::string& name,
                      std::int32_t row, std::uint32_t icon) {
        const auto unit = pattern_lines_ * steps;
        std::vector<Performed> events;
        for (std::size_t i = 0; i < items.size();) {
            const auto start = items[i].start / unit * unit;
            auto end = start + unit;
            events.clear();
            for (; i < items.size() && items[i].start < end; ++i) {
                const auto& item = items[i];
                end = std::max(end, (item.end + unit - 1) / unit * unit);
                auto event = item.event;
                event.module = static_cast<std::uint32_t>(module);
                event.position = position_of(item.start);
                events.push_back(event);
                if (event.type == Performed::Type::note_on) {
                    event.type = Performed::Type::note_off;
                    event.position = position_of(item.end);
                    events.push_back(event);
                }
            }
            add_pattern(events, (end - start) / steps, name, row, icon);
        }
    }

    static engine::SongPosition position_of(std::int64_t time) {
        return {time / steps,
                static_cast<std::uint32_t>(time % steps * (engine::SongPosition::parts / steps))};
    }

    void add_pattern(const std::vector<Performed>& events, std::int64_t lines,
                     const std::string& name, std::int32_t row, std::uint32_t icon) {
        const auto notes = static_cast<std::size_t>(
            std::ranges::count(events, Performed::Type::note_on, &Performed::type));
        if (song_.patterns.size() >= max_patterns || cells_ >= max_cells) {
            left_out_ += notes;
            return;
        }
        const RecordOptions options{
            .fit_to_grid = true, .quantize_controllers = true, .grid_lines = pattern_lines_};
        const auto added = add_recording(song_, events, 0, ticks_per_line,
                                         row * core::PatternSlot::supertrack_height, options, icon);
        left_out_ += notes - std::min(notes, added.notes);
        auto* const pattern = added.slot ? core::pattern_for_slot(song_, *added.slot) : nullptr;
        if (pattern == nullptr) {
            return;
        }
        // Notes end with their pattern, and need no line for it behind the last one.
        if (lines < pattern->lines) {
            core::resize_pattern(*pattern, pattern->tracks, static_cast<std::uint32_t>(lines));
        }
        pattern->name = name;
        cells_ += pattern->events.size();
    }

    void report() {
        using enum formats::IssueKind;
        if (programs_ != 0) {
            issues_.add(unsupported,
                        "MIDI files only name their instruments. Simple sounds stand for them", 0);
        }
        if (bends_ != 0) {
            issues_.add(unsupported, "Pitch bends are left out", 0, bends_);
        }
        if (left_out_ != 0) {
            issues_.add(unsupported, "There is no room for some notes", 0, left_out_);
        }
    }

    const formats::MidiFile& file_;
    formats::IssueList issues_;
    std::array<Channel, 16> channels_;
    std::vector<Part> parts_;
    core::Project song_;
    std::int64_t pattern_lines_ = 64;
    std::size_t cells_ = 0;
    std::size_t left_out_ = 0; ///< Notes.
    std::size_t bends_ = 0;
    std::size_t programs_ = 0;
};

} // namespace

formats::ImportResult<core::Project> song_from_midi(const formats::MidiFile& file) {
    return MidiImporter(file).run();
}

} // namespace tracker::editor
