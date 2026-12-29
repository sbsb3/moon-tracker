#include "app/settings.h"

#include "editor/document.h"
#include "formats/file_io.h"
#include "formats/json.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <optional>
#include <span>
#include <system_error>

namespace tracker::app {

namespace {

constexpr std::uint32_t min_buffer = 16;
constexpr std::uint32_t max_buffer = 16384;
constexpr float percent = 100.0F;
constexpr std::string_view alternative_keys = "alternative";
constexpr std::array<std::string_view, toolbar_count> toolbar_keys{"toolbar_upper", "toolbar_lower",
                                                                   "toolbar_floating"};
constexpr auto picture_names = core::module_picture_names;

void append_member(std::string& out, std::string_view name, std::string_view text) {
    formats::append_json_string(out, name);
    out += ": ";
    // Device names come from the system and could be anything.
    formats::append_json_string(out, formats::is_utf8(text) ? text : std::string_view());
}

void append_layout(std::string& out, std::string_view name, const Arrangement& layout) {
    out += std::format("\"{}\": [{}, {}, {}],\n  ", name, layout.pattern, layout.timeline,
                       layout.controllers);
}

std::optional<Arrangement> read_layout(const formats::JsonValue& value) {
    std::array<std::int32_t, 3> shares{};
    if (value.children.size() != shares.size()) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < shares.size(); ++i) {
        const auto share = value.children[i].as_integer();
        if (!share || *share < 0 || *share > Arrangement::whole) {
            return std::nullopt;
        }
        shares[i] = static_cast<std::int32_t>(*share);
    }
    const Arrangement layout{shares[0], shares[1], shares[2]};
    return layout.valid() ? std::optional(layout) : std::nullopt;
}

void read_chords(const formats::JsonValue& value, Action action, Shortcuts& shortcuts) {
    for (std::size_t place = 0; place < value.children.size(); ++place) {
        const auto text = value.children[place].as_string();
        if (const auto chord = text ? parse_chord(*text) : std::nullopt) {
            shortcuts.set(action, place, *chord);
        }
    }
}

/// Only the colours that were changed, so that better defaults reach everybody.
void append_theme(std::string& out, const ThemeSettings& settings) {
    out += std::format("\"theme\": \"{}\",\n  \"theme_colors\": {{", info(settings.base).id);
    for (std::size_t i = 0; i < theme_count; ++i) {
        const auto base = static_cast<ThemeBase>(i);
        out += std::format("{}\n    \"{}\": {{", i == 0 ? "" : ",", info(base).id);
        bool first = true;
        for (const auto& color : theme_colors()) {
            const auto value = color.get(settings.themes.at(i));
            if (value != color.get(original(base))) {
                out +=
                    std::format("{}\"{}\": \"{}\"", first ? "" : ", ", color.id, color_text(value));
                first = false;
            }
        }
        out += "}";
    }
    out += "\n  },\n  ";
}

void read_colors(const formats::JsonValue& value, ThemeSettings& settings) {
    for (const auto& changes : value.children) {
        const auto base = find_theme(changes.name);
        if (!base) {
            continue;
        }
        for (const auto& change : changes.children) {
            const auto color = parse_color(change.as_string().value_or(""));
            const auto found = std::ranges::find(theme_colors(), change.name, &ColorInfo::id);
            if (color && found != theme_colors().end()) {
                found->set(settings.themes.at(static_cast<std::size_t>(*base)), *color);
            }
        }
    }
}

void append_midi(std::string& out, const editor::MidiSettings& midi) {
    out += std::format("\"midi_every_device\": {},\n  \"midi_devices\": [", midi.every_device);
    for (std::size_t i = 0; i < midi.devices.size(); ++i) {
        const auto& device = midi.devices.at(i);
        out += i == 0 ? "{" : ", {";
        append_member(out, "port", device.port);
        out += std::format(", \"channel\": {}}}", device.channel);
    }
    out += std::format("],\n  \"midi_note_channel\": {},\n  \"midi_octaves\": {},\n  "
                       "\"midi_ignore_velocity\": {},\n  ",
                       midi.note_channel, midi.octaves, midi.ignore_velocity);
    append_member(out, "midi_sync_port", midi.sync_port);
    out += ",\n  ";
}

void read_devices(const formats::JsonValue& value, editor::MidiSettings& midi) {
    for (std::size_t i = 0; i < std::min(value.children.size(), midi.devices.size()); ++i) {
        auto& device = midi.devices.at(i);
        for (const auto& member : value.children[i].children) {
            if (member.name == "port") {
                device.port = member.as_string().value_or("");
            } else if (member.name == "channel") {
                editor::MidiSettings::set_channel(device.channel, member.as_integer().value_or(0));
            }
        }
    }
}

} // namespace

void Settings::set_scale(float value) {
    // Whole percents, so that many small steps don't drift, and the file gives the same number.
    scale = std::round(std::clamp(value, min_scale, max_scale) * percent) / percent;
}

void Settings::set_keyboard_size(std::int64_t value) {
    keyboard_size =
        static_cast<std::int32_t>(std::clamp<std::int64_t>(value, 1, max_keyboard_size));
}

void Settings::add_recent(const std::filesystem::path& path) {
    std::erase(recent, path);
    recent.insert(recent.begin(), path);
    recent.resize(std::min(recent.size(), max_recent));
}

std::string write_settings(const Settings& settings) {
    std::string out = std::format("{{\n  \"scale_percent\": {},\n  \"keyboard\": {},\n  "
                                  "\"keyboard_size\": {},\n  ",
                                  std::lround(settings.scale * percent), settings.keyboard,
                                  settings.keyboard_size);
    append_layout(out, "layout", settings.layout);
    append_layout(out, "full_layout", settings.full_layout);
    out += std::format("\"pattern_percent\": {},\n  \"pattern_controls\": {},\n  "
                       "\"pattern_hexadecimal\": {},\n  ",
                       settings.pattern.percent, settings.pattern.controls,
                       settings.pattern.hexadecimal);
    out += std::format("\"module_level\": {},\n  \"module_picture\": \"{}\",\n  "
                       "\"module_grid\": {},\n  ",
                       settings.modules.level,
                       picture_names.at(static_cast<std::size_t>(settings.modules.picture)),
                       settings.modules.grid);
    out +=
        std::format("\"pattern_first_line\": {},\n  \"timeline_snap\": {},\n  "
                    "\"timeline_columns\": {},\n  \"timeline_rows\": {},\n  "
                    "\"timeline_vertical\": {},\n  \"repeat\": {},\n  ",
                    settings.pattern.first_line, settings.timeline.snap, settings.timeline.columns,
                    settings.timeline.rows, settings.timeline.vertical, settings.timeline.repeat);
    out += std::format("\"record_metronome\": {},\n  \"record_fit_to_grid\": {},\n  "
                       "\"record_quantize_notes\": {},\n  "
                       "\"record_quantize_controllers\": {},\n  ",
                       settings.record.metronome, settings.record.options.fit_to_grid,
                       settings.record.options.quantize_notes,
                       settings.record.options.quantize_controllers);
    out += std::format("\"reopen_last\": {},\n  \"keep_previous\": {},\n  "
                       "\"autosave_seconds\": {},\n  ",
                       settings.files.reopen, settings.files.keep_previous,
                       settings.files.autosave_seconds);
    append_theme(out, settings.theme);
    out += std::format("\"toolbar_visible\": {},\n  ", settings.toolbars.floating);
    for (std::size_t i = 0; i < toolbar_count; ++i) {
        const auto& text = settings.toolbars.texts.at(i);
        if (text != default_toolbar(static_cast<ToolbarPlace>(i))) {
            append_member(out, toolbar_keys.at(i), text);
            out += ",\n  ";
        }
    }
    append_midi(out, settings.sound.midi);
    append_member(out, "driver", settings.sound.driver);
    out += ",\n  ";
    append_member(out, "output", settings.sound.output);
    out += std::format(",\n  \"listen\": {},\n  ", settings.sound.listen);
    append_member(out, "input", settings.sound.input);
    out += std::format(",\n  \"sample_rate\": {},\n  \"buffer_frames\": {},\n  ",
                       settings.sound.sample_rate, settings.sound.buffer_frames);
    out += std::format("\"frame_rate\": {},\n  \"double_click\": {},\n  \"window_size\": [{}, {}],"
                       "\n  \"window_maximized\": {},\n  \"recent\": [",
                       settings.window.frame_rate, settings.window.double_click,
                       settings.window.width, settings.window.height, settings.window.maximized);
    bool first = true;
    for (const auto& path : settings.recent) {
        const auto text = editor::to_utf8(path);
        if (formats::is_utf8(text)) {
            out += first ? "\n    " : ",\n    ";
            formats::append_json_string(out, text);
            first = false;
        }
    }
    // Only the ones that were changed, so that better defaults reach everybody.
    const auto preset = settings.shortcuts.preset();
    out += std::format("\n  ],\n  \"shortcut_preset\": \"{}\",\n  \"shortcuts\": {{",
                       preset == KeyPreset::sunvox ? "sunvox" : alternative_keys);
    first = true;
    for (std::size_t i = 0; i < action_count; ++i) {
        const auto& action = info(static_cast<Action>(i));
        const auto& chords = settings.shortcuts[action.action];
        if (chords != action.chords(preset)) {
            out += first ? "\n    " : ",\n    ";
            formats::append_json_string(out, action.id);
            out += ": [";
            formats::append_json_string(out, chord_text(chords[0]));
            out += ", ";
            formats::append_json_string(out, chord_text(chords[1]));
            out += "]";
            first = false;
        }
    }
    return out + "\n  }\n}\n";
}

Settings read_settings(std::string_view json) {
    Settings settings;
    const auto root = formats::parse_json(json);
    if (!root.value) {
        return settings;
    }
    for (const auto& member : root.value->children) {
        if (member.name == "shortcut_preset" && member.as_string() == alternative_keys) {
            settings.shortcuts.reset(KeyPreset::alternative); // Before any changes to it.
        }
    }
    for (const auto& member : root.value->children) {
        const auto number = member.as_integer();
        if (member.name == "scale_percent" && number) {
            settings.set_scale(static_cast<float>(*number) / percent);
        } else if (member.name == "keyboard") {
            settings.keyboard = member.source != "false";
        } else if (member.name == "keyboard_size" && number) {
            settings.set_keyboard_size(*number);
        } else if (member.name == "layout") {
            settings.layout = read_layout(member).value_or(settings.layout);
        } else if (member.name == "full_layout") {
            if (const auto layout = read_layout(member); layout && layout->shows_all()) {
                settings.full_layout = *layout;
            }
        } else if (member.name == "pattern_percent" && number) {
            settings.pattern.set_percent(*number);
        } else if (member.name == "pattern_controls") {
            settings.pattern.controls = member.source != "false";
        } else if (member.name == "pattern_hexadecimal") {
            settings.pattern.hexadecimal = member.source == "true";
        } else if (member.name == "module_level") {
            settings.modules.level = member.source != "false";
        } else if (member.name == "module_picture") {
            const auto name = std::ranges::find(picture_names, member.as_string().value_or(""));
            if (name != picture_names.end()) {
                settings.modules.picture = static_cast<ModulePicture>(name - picture_names.begin());
            }
        } else if (member.name == "module_grid" && number) {
            settings.modules.set_grid(*number);
        } else if (member.name == "pattern_first_line" && number) {
            settings.pattern.first_line = *number == 1 ? 1 : 0;
        } else if (member.name == "timeline_snap") {
            settings.timeline.snap = member.source != "false";
        } else if (member.name == "timeline_columns" && number) {
            settings.timeline.set_grid(*number, settings.timeline.rows);
        } else if (member.name == "timeline_rows" && number) {
            settings.timeline.set_grid(settings.timeline.columns, *number);
        } else if (member.name == "timeline_vertical") {
            settings.timeline.vertical = member.source == "true";
        } else if (member.name == "repeat") {
            settings.timeline.repeat = member.source != "false";
        } else if (member.name == "record_metronome") {
            settings.record.metronome = member.source == "true";
        } else if (member.name == "record_fit_to_grid") {
            settings.record.options.fit_to_grid = member.source != "false";
        } else if (member.name == "record_quantize_notes") {
            settings.record.options.quantize_notes = member.source == "true";
        } else if (member.name == "record_quantize_controllers") {
            settings.record.options.quantize_controllers = member.source == "true";
        } else if (member.name == "reopen_last") {
            settings.files.reopen = member.source == "true";
        } else if (member.name == "keep_previous") {
            settings.files.keep_previous = member.source == "true";
        } else if (member.name == "autosave_seconds" && number) {
            settings.files.set_autosave(*number);
        } else if (member.name == "theme") {
            settings.theme.base =
                find_theme(member.as_string().value_or("")).value_or(settings.theme.base);
        } else if (member.name == "theme_colors") {
            read_colors(member, settings.theme);
        } else if (member.name == "toolbar_visible") {
            settings.toolbars.floating = member.source == "true";
        } else if (const auto place = std::ranges::find(toolbar_keys, member.name);
                   place != toolbar_keys.end()) {
            const auto text = member.as_string();
            if (text && text->size() <= Toolbar::max_text) {
                settings.toolbars.texts.at(static_cast<std::size_t>(place - toolbar_keys.begin())) =
                    *text;
            }
        } else if (member.name == "driver") {
            settings.sound.driver = member.as_string().value_or("");
        } else if (member.name == "listen") {
            settings.sound.listen = member.source == "true";
        } else if (member.name == "input") {
            settings.sound.input = member.as_string().value_or("");
        } else if (member.name == "sample_rate" && number) {
            settings.sound.set_sample_rate(*number);
        } else if (member.name == "frame_rate" && number) {
            settings.window.set_frame_rate(*number);
        } else if (member.name == "double_click" && number) {
            settings.window.set_double_click(*number);
        } else if (member.name == "window_size" && member.children.size() == 2) {
            const auto width = member.children[0].as_integer();
            const auto height = member.children[1].as_integer();
            if (width && height) {
                settings.window.set_size(*width, *height);
            }
        } else if (member.name == "window_maximized") {
            settings.window.maximized = member.source == "true";
        } else if (member.name == "output") {
            settings.sound.output = member.as_string().value_or("");
        } else if (member.name == "buffer_frames" && number) {
            settings.sound.buffer_frames = static_cast<std::uint32_t>(
                std::clamp<std::int64_t>(*number, min_buffer, max_buffer));
        } else if (member.name == "midi_every_device") {
            settings.sound.midi.every_device = member.source != "false";
        } else if (member.name == "midi_devices") {
            read_devices(member, settings.sound.midi);
        } else if (member.name == "midi_note_channel" && number) {
            editor::MidiSettings::set_channel(settings.sound.midi.note_channel, *number);
        } else if (member.name == "midi_octaves" && number) {
            settings.sound.midi.set_octaves(*number);
        } else if (member.name == "midi_ignore_velocity") {
            settings.sound.midi.ignore_velocity = member.source == "true";
        } else if (member.name == "midi_sync_port") {
            settings.sound.midi.sync_port = member.as_string().value_or("");
        } else if (member.name == "recent") {
            for (const auto& path : member.children) {
                const auto text = path.as_string();
                if (text && !text->empty() && settings.recent.size() < Settings::max_recent) {
                    settings.recent.push_back(editor::from_utf8(*text));
                }
            }
        } else if (member.name == "shortcuts") {
            for (std::size_t i = 0; i < action_count; ++i) {
                const auto& action = info(static_cast<Action>(i));
                for (const auto& shortcut : member.children) {
                    if (shortcut.name == action.id && shortcut.children.size() == Chords{}.size()) {
                        read_chords(shortcut, action.action, settings.shortcuts);
                    }
                }
            }
        }
    }
    return settings;
}

Settings load_settings(const std::filesystem::path& file) {
    const auto contents = formats::read_file(file);
    return read_settings({reinterpret_cast<const char*>(contents.bytes.data()),
                          contents.error.empty() ? contents.bytes.size() : 0});
}

std::string save_settings(const Settings& settings, const std::filesystem::path& file) {
    std::error_code ignored;
    std::filesystem::create_directories(file.parent_path(), ignored);
    const auto text = write_settings(settings);
    return formats::replace_file(file, std::as_bytes(std::span<const char>(text)));
}

} // namespace tracker::app
