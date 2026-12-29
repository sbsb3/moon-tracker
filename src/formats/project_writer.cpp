#include "formats/json.h"
#include "formats/project_file.h"
#include "formats/zip.h"

#include <concepts>
#include <format>
#include <set>
#include <string_view>
#include <utility>
#include <variant>

namespace tracker::formats {
namespace {

/// Larger blocks of data get a file of their own.
constexpr std::size_t max_inline_data = 64;

std::string hex_text(std::span<const std::byte> data) {
    constexpr std::string_view digits = "0123456789abcdef";
    std::string text;
    text.reserve(data.size() * 2);
    for (const auto byte : data) {
        text.push_back(digits[std::to_integer<std::size_t>(byte >> 4U)]);
        text.push_back(digits[std::to_integer<std::size_t>(byte & std::byte{0x0F})]);
    }
    return text;
}

/// Writes indented JSON, one member or element per line.
class JsonWriter {
public:
    void key(std::string_view name) {
        next();
        append_json_string(out_, name);
        out_ += ": ";
        after_key_ = true;
    }
    void open(char bracket) {
        next();
        out_.push_back(bracket);
        ++depth_;
        first_ = true;
    }
    void close(char bracket) {
        --depth_;
        if (!first_) {
            new_line();
        }
        out_.push_back(bracket);
        first_ = false;
    }
    void raw(std::string_view json) {
        next();
        out_ += json;
    }
    void string(std::string_view text) {
        next();
        append_json_string(out_, text);
    }

    void member(std::string_view name, std::integral auto value) {
        key(name);
        raw(std::to_string(value));
    }
    /// SunVox doesn't say how text is encoded, so it isn't always UTF-8.
    void member(std::string_view name, std::string_view text) {
        key(name);
        if (is_utf8(text)) {
            string(text);
        } else {
            open('{');
            key("bytes");
            string(hex_text(std::as_bytes(std::span(text))));
            close('}');
        }
    }
    void member(std::string_view name, const std::vector<std::int32_t>& values) {
        std::string list = "[";
        for (const auto value : values) {
            list += std::format("{}{}", list.size() > 1 ? ", " : "", value);
        }
        key(name);
        raw(list + "]");
    }
    void member(std::string_view name, const core::Color& color) {
        member(name, std::string_view(
                         std::format("#{:02x}{:02x}{:02x}", color.red, color.green, color.blue)));
    }

    [[nodiscard]] std::string finish() { return std::move(out_) + "\n"; }

private:
    void new_line() {
        out_.push_back('\n');
        out_.append(depth_, '\t');
    }
    /// Separates a value from what comes before.
    void next() {
        if (std::exchange(after_key_, false)) {
            return;
        }
        if (depth_ > 0) {
            if (!first_) {
                out_.push_back(',');
            }
            new_line();
        }
        first_ = false;
    }

    std::string out_;
    std::size_t depth_ = 0;
    bool first_ = true;
    bool after_key_ = false;
};

class ProjectWriter {
public:
    std::vector<std::byte> run(const core::Project& project) {
        project_ = &project;
        for (const auto& file : project.foreign_files) {
            paths_.insert(file.path);
        }
        json_.open('{');
        json_.member("format", std::string_view("tracker-project"));
        json_.member("version", project_format_version);
        json_.member("name", std::string_view(project_->name));
        json_.member("bpm", project_->bpm);
        json_.member("ticks_per_line", project_->ticks_per_line);
        json_.member("delays", std::string_view(project_->whole_tick_delays ? "ticks" : "exact"));
        json_.member("restart_line", project_->restart_line);
        json_.member("global_volume", project_->global_volume);
        json_.member("grid_beat", project_->grid_beat);
        json_.member("grid_bar", project_->grid_bar);
        json_.member("sync", project_->sync);
        json_.member("flags", project_->flags);
        json_.member("sunvox_version", project_->version);
        json_.member("sunvox_base_version", project_->base_version);
        json_.key("modules");
        json_.open('[');
        for (std::size_t slot = 0; slot < project_->modules.size(); ++slot) {
            if (const auto& module = project_->modules[slot]) {
                write_module(*module, std::format("modules/{}", slot));
            } else {
                json_.raw("null");
            }
        }
        json_.close(']');
        json_.key("patterns");
        json_.open('[');
        for (std::size_t slot = 0; slot < project_->patterns.size(); ++slot) {
            write_slot(project_->patterns[slot], std::format("patterns/{}", slot));
        }
        json_.close(']');
        write_foreign(project_->foreign, project_->foreign_members, "project");
        json_.close('}');
        return finish("project.json", project.foreign_files);
    }

    /// A single module as a file of its own.
    std::vector<std::byte> run(const core::Module& module) {
        json_.open('{');
        json_.member("format", std::string_view("tracker-module"));
        json_.member("version", project_format_version);
        json_.key("module");
        write_module(module, "module");
        json_.close('}');
        return finish("module.json", {});
    }

private:
    std::vector<std::byte> finish(std::string_view main_path,
                                  const std::vector<core::ForeignFile>& others) {
        const auto text = json_.finish();
        ZipWriter zip;
        zip.add(main_path, std::as_bytes(std::span(text)));
        for (const auto& [path, data] : files_) {
            zip.add(path, data);
        }
        for (const auto& file : others) {
            zip.add(file.path, file.data);
        }
        return zip.finish();
    }

    void write_module(const core::Module& module, const std::string& folder) {
        json_.open('{');
        json_.member("type", std::string_view(module.type));
        json_.member("name", std::string_view(module.name));
        json_.member("flags", module.flags);
        json_.member("finetune", module.finetune);
        json_.member("relative_note", module.relative_note);
        json_.member("x", module.x);
        json_.member("y", module.y);
        json_.member("layer", module.layer);
        json_.member("scale", module.scale);
        if (module.color) {
            json_.member("color", *module.color);
        }
        if (module.picture) {
            json_.member("picture",
                         core::module_picture_names.at(static_cast<std::size_t>(*module.picture)));
        }
        json_.member("inputs", module.inputs);
        if (!module.input_ports.empty()) {
            json_.member("input_ports", module.input_ports);
        }
        if (!module.input_targets.empty()) {
            json_.member("input_targets", module.input_targets);
        }
        json_.member("controllers", module.controllers);
        if (module.midi_notes.when != core::MidiNotes::When::selected) {
            const bool always = module.midi_notes.when == core::MidiNotes::When::always;
            json_.member("midi_notes", std::string_view(always ? "always" : "never"));
        }
        if (module.midi_notes.channel != core::MidiNotes::any_channel) {
            json_.member("midi_channel", module.midi_notes.channel);
        }
        if (const auto& output = module.midi_output; output != core::MidiOutput{}) {
            json_.member("midi_out", std::string_view(output.port));
            json_.member("midi_out_channel", output.channel);
            json_.member("midi_out_bank", output.bank);
            json_.member("midi_out_program", output.program);
        }
        if (!module.midi_controls.empty()) {
            json_.key("midi_controls");
            json_.open('[');
            for (const auto& control : module.midi_controls) {
                json_.open('{');
                json_.member("controller", control.controller);
                json_.member("channel", control.channel);
                json_.member("number", control.number);
                json_.member("first", control.first);
                json_.member("last", control.last);
                json_.close('}');
            }
            json_.close(']');
        }
        if (module.data_slots != 0) {
            json_.member("data_slots", module.data_slots);
        }
        if (!module.data.empty()) {
            json_.key("data");
            json_.open('[');
            for (const auto& data : module.data) {
                json_.open('{');
                json_.member("index", data.index);
                if (data.flags) {
                    json_.member("flags", *data.flags);
                }
                if (data.sample_rate) {
                    json_.member("sample_rate", *data.sample_rate);
                }
                write_data(data.bytes, folder);
                json_.close('}');
            }
            json_.close(']');
        }
        write_foreign(module.foreign, module.foreign_members, folder);
        json_.close('}');
    }

    void write_slot(const core::PatternSlot& slot, const std::string& folder) {
        if (slot == core::PatternSlot{}) {
            json_.raw("null");
            return;
        }
        json_.open('{');
        json_.member("x", slot.x);
        json_.member("y", slot.y);
        json_.member("flags", slot.flags);
        if (const auto* clone = std::get_if<core::PatternClone>(&slot.content)) {
            json_.member("clone_of", clone->source);
        } else if (const auto* pattern = std::get_if<core::Pattern>(&slot.content)) {
            json_.key("pattern");
            write_pattern(*pattern);
        }
        write_foreign(slot.foreign, slot.foreign_members, folder);
        json_.close('}');
    }

    void write_pattern(const core::Pattern& pattern) {
        json_.open('{');
        json_.member("name", std::string_view(pattern.name));
        json_.member("tracks", pattern.tracks);
        json_.member("lines", pattern.lines);
        json_.member("height", pattern.height);
        json_.member("appearance", pattern.appearance);
        json_.member("foreground", pattern.foreground);
        json_.member("background", pattern.background);
        if (pattern.icon) {
            json_.member("icon", std::string_view(hex_text(*pattern.icon)));
        }
        if (pattern.events.size() != std::uint64_t{pattern.tracks} * pattern.lines) {
            json_.member("stored_events", pattern.events.size());
        }
        json_.key("events");
        json_.open('[');
        for (std::size_t i = 0; i < pattern.events.size() && pattern.tracks != 0; ++i) {
            const auto& event = pattern.events[i];
            if (event != core::NoteEvent{}) {
                json_.string(std::format(
                    "{} {} {} {} {} {} {} {}", i / pattern.tracks, i % pattern.tracks, event.note,
                    event.velocity, event.module, event.controller, event.effect, event.value));
            }
        }
        json_.close(']');
        json_.close('}');
    }

    void write_foreign(const std::vector<core::ForeignChunk>& chunks,
                       const std::vector<core::ForeignMember>& members, const std::string& folder) {
        if (!chunks.empty()) {
            json_.key("sunvox_chunks");
            json_.open('[');
            for (const auto& chunk : chunks) {
                json_.open('{');
                json_.member("id", std::string_view(chunk.id.data(), chunk.id.size()));
                write_data(chunk.data, folder);
                json_.close('}');
            }
            json_.close(']');
        }
        for (const auto& member : members) {
            json_.key(member.name);
            json_.raw(member.json);
        }
    }

    void write_data(const std::vector<std::byte>& data, const std::string& folder) {
        if (data.size() <= max_inline_data) {
            json_.member("hex", std::string_view(hex_text(data)));
            return;
        }
        // Skip names that a file we don't know already has.
        if (folder != folder_) {
            folder_ = folder;
            number_ = 0;
        }
        std::string path;
        do {
            path = std::format("{}/{}.bin", folder, number_++);
        } while (!paths_.insert(path).second);
        json_.member("file", std::string_view(path));
        files_.emplace_back(std::move(path), std::span(data));
    }

    const core::Project* project_ = nullptr;
    JsonWriter json_;
    std::vector<std::pair<std::string, std::span<const std::byte>>> files_;
    std::set<std::string> paths_;
    std::string folder_; ///< Of the latest file.
    std::size_t number_ = 0;
};

} // namespace

WrittenProject write_project(const core::Project& project) {
    auto bytes = ProjectWriter().run(project);
    if (bytes.empty()) {
        return {{}, "the project is too large for the file format"};
    }
    const auto check = read_project(bytes, 0);
    if (!check.value) {
        return {{}, "the saved project couldn't be read back: " + check.error};
    }
    if (*check.value != project) {
        return {{}, "the project has contents that the file format can't hold"};
    }
    return {std::move(bytes), {}};
}

WrittenProject write_module(core::Module module) {
    module.inputs.clear();
    module.input_ports.clear();
    module.input_targets.clear();
    auto bytes = ProjectWriter().run(module);
    if (bytes.empty()) {
        return {{}, "the module is too large for the file format"};
    }
    const auto check = read_module(bytes, 0);
    if (!check.value) {
        return {{}, "the saved module couldn't be read back: " + check.error};
    }
    if (*check.value != module) {
        return {{}, "the module has contents that the file format can't hold"};
    }
    return {std::move(bytes), {}};
}

} // namespace tracker::formats
