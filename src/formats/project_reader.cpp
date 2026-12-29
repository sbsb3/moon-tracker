#include "formats/json.h"
#include "formats/project_check.h"
#include "formats/project_file.h"
#include "formats/sunvox_import.h"
#include "formats/zip.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <limits>
#include <map>
#include <string_view>
#include <utility>

namespace tracker::formats {
namespace {

using core::Module;
using core::Pattern;
using core::PatternSlot;
using core::Project;

constexpr std::string_view project_path = "project.json";
constexpr std::string_view module_path = "module.json";

std::optional<std::vector<std::byte>> parse_hex(std::string_view text) {
    if (text.size() % 2 != 0) {
        return std::nullopt;
    }
    std::vector<std::byte> bytes(text.size() / 2);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        std::uint8_t value = 0;
        const auto* const start = text.data() + 2 * i;
        if (std::from_chars(start, start + 2, value, 16).ptr != start + 2) {
            return std::nullopt;
        }
        bytes[i] = static_cast<std::byte>(value);
    }
    return bytes;
}

/// The members of a JSON object. Those that nobody asked for are left over at the end.
class Members {
public:
    /// `where` names the object in issues.
    Members(const JsonValue& object, std::string where, IssueList& issues)
        : object_(&object), where_(std::move(where)), issues_(&issues),
          used_(object.children.size()) {
        if (object.kind != JsonValue::Kind::object) {
            issues_->damaged(where_ + " isn't an object", 0);
            used_.assign(used_.size(), true); // Elements of an array aren't members.
            object_ = nullptr;
        }
    }

    [[nodiscard]] const std::string& where() const noexcept { return where_; }

    /// Null if there is no such member.
    const JsonValue* take(std::string_view name) {
        if (object_ != nullptr) {
            for (std::size_t i = 0; i < object_->children.size(); ++i) {
                if (object_->children[i].name == name) {
                    used_[i] = true;
                    return &object_->children[i];
                }
            }
        }
        return nullptr;
    }

    /// Reports a member whose value can't be used.
    void bad(std::string_view name) {
        issues_->damaged(std::format("{}: bad value of '{}'", where_, name), 0);
    }

    /// Leaves `out` unchanged if there is no usable value.
    template <typename Integer>
    void integer(std::string_view name, Integer& out,
                 std::int64_t lowest = std::numeric_limits<Integer>::min(),
                 std::int64_t highest = std::numeric_limits<Integer>::max()) {
        if (const auto* member = take(name)) {
            const auto value = member->as_integer();
            if (value && *value >= lowest && *value <= highest) {
                out = static_cast<Integer>(*value);
            } else {
                bad(name);
            }
        }
    }
    template <typename Integer> void integer(std::string_view name, std::optional<Integer>& out) {
        constexpr auto missing = std::int64_t{-1};
        static_assert(std::is_same_v<Integer, std::uint32_t>);
        std::int64_t value = missing;
        integer(name, value, 0, std::numeric_limits<Integer>::max());
        if (value != missing) {
            out = static_cast<Integer>(value);
        }
    }

    void text(std::string_view name, std::string& out) {
        const auto* member = take(name);
        if (member == nullptr) {
            return;
        }
        auto value = member->as_string();
        if (!value && member->kind == JsonValue::Kind::object && member->children.size() == 1 &&
            member->children[0].name == "bytes") {
            const auto hex = member->children[0].as_string();
            if (const auto bytes = hex ? parse_hex(*hex) : std::nullopt) {
                value.emplace();
                for (const auto byte : *bytes) {
                    value->push_back(static_cast<char>(std::to_integer<unsigned char>(byte)));
                }
            }
        }
        if (value) {
            out = std::move(*value);
        } else {
            bad(name);
        }
    }

    std::optional<core::Color> color(std::string_view name) {
        const auto* member = take(name);
        if (member == nullptr) {
            return std::nullopt;
        }
        const auto text = member->as_string();
        const auto bytes = text && text->size() == 7 && text->front() == '#'
                               ? parse_hex(std::string_view(*text).substr(1))
                               : std::nullopt;
        if (!bytes) {
            bad(name);
            return std::nullopt;
        }
        const auto part = [&](std::size_t i) { return std::to_integer<std::uint8_t>((*bytes)[i]); };
        return core::Color{part(0), part(1), part(2)};
    }

    /// The elements of an array; none if it is missing.
    std::span<const JsonValue> array(std::string_view name) {
        const auto* member = take(name);
        if (member == nullptr) {
            return {};
        }
        if (member->kind != JsonValue::Kind::array) {
            bad(name);
            return {};
        }
        return member->children;
    }

    void integers(std::string_view name, std::vector<std::int32_t>& out) {
        for (const auto& element : array(name)) {
            const auto value = element.as_integer();
            const bool ok = value && std::in_range<std::int32_t>(*value);
            if (!ok) {
                bad(name);
            }
            // The position matters, so keep it.
            out.push_back(ok ? static_cast<std::int32_t>(*value) : 0);
        }
    }

    /// Keeps the members that are left over.
    void keep_rest(std::vector<core::ForeignMember>& out) {
        for_rest([&](const JsonValue& member) {
            out.push_back({member.name, std::string(member.source)});
            issues_->add(IssueKind::unknown,
                         std::format("unknown member '{}'", printable(member.name)), 0);
        });
    }
    /// For objects that have no place for them.
    void report_rest() {
        for_rest([&](const JsonValue& member) {
            issues_->damaged(
                std::format("{}: unknown member '{}' is left out", where_, printable(member.name)),
                0);
        });
    }

private:
    template <typename Function> void for_rest(Function function) {
        for (std::size_t i = 0; i < used_.size(); ++i) {
            if (!used_[i]) {
                function(object_->children[i]);
            }
        }
    }

    const JsonValue* object_;
    std::string where_;
    IssueList* issues_;
    std::vector<bool> used_;
};

class ProjectReader {
public:
    ImportResult<Project> run(std::span<const std::byte> file, std::uint32_t levels) {
        auto error = open(file, project_path);
        if (error.empty()) {
            error = read(*json_.value);
        }
        if (!error.empty()) {
            return {std::nullopt, std::move(error), issues_.take()};
        }
        keep_files();
        check_project(project_, issues_, levels);
        return {std::move(project_), {}, issues_.take()};
    }

    ImportResult<Module> run_module(std::span<const std::byte> file, std::uint32_t levels) {
        if (auto error = open(file, module_path); !error.empty()) {
            return {std::nullopt, std::move(error), {}};
        }
        Members members(*json_.value, "file", issues_);
        if (auto error = check_format(members, "module"); !error.empty()) {
            return {std::nullopt, std::move(error), issues_.take()};
        }
        const auto* const value = members.take("module");
        if (value == nullptr || value->kind != JsonValue::Kind::object) {
            return {std::nullopt, "the file contains no module", issues_.take()};
        }
        auto module = read_module(*value, "module");
        if (module.type.empty()) {
            return {std::nullopt, "the module has no type", issues_.take()};
        }
        members.report_rest();
        for (const auto& [path, entry] : files_) {
            issues_.damaged(std::format("unknown file '{}' is left out", printable(path)), 0);
        }
        check_song_inside(module, issues_, levels);
        return {std::move(module), {}, issues_.take()};
    }

private:
    /// Reads the directory and the JSON file. Returns why the file is rejected, or nothing.
    std::string open(std::span<const std::byte> file, std::string_view main_path) {
        contents_ = list_zip(file);
        if (!contents_.error.empty()) {
            return contents_.error;
        }
        const auto find = [&](std::string_view path) {
            return std::ranges::find(contents_.entries, path, &ZipEntry::path);
        };
        const auto main = find(main_path);
        if (main == contents_.entries.end()) {
            if (find(module_path) != contents_.entries.end()) {
                return "the file contains a single module, not a song";
            }
            if (find(project_path) != contents_.entries.end()) {
                return "the file contains a song, not a single module";
            }
            return std::format("the ZIP archive has no {}", main_path);
        }
        if (main->size > ProjectLimits::json_size) {
            return std::format("{} is too large", main_path);
        }
        auto bytes = read_zip_entry(*main);
        if (!bytes) {
            return std::format("{} is damaged", main_path);
        }
        text_ = std::move(*bytes);
        json_ = parse_json({reinterpret_cast<const char*>(text_.data()), text_.size()});
        if (!json_.value) {
            return std::format("{}: {}", main_path, json_.error);
        }
        for (const auto& entry : contents_.entries) {
            if (entry.path != main_path) {
                files_.emplace(entry.path, &entry);
            }
        }
        return {};
    }

    /// Checks what the file says that it is. Returns why it is rejected, or nothing.
    static std::string check_format(Members& members, std::string_view kind) {
        std::string format;
        members.text("format", format);
        if (format != std::format("tracker-{}", kind)) {
            return std::format("{0}.json doesn't describe a {0}", kind);
        }
        std::int64_t version = 0;
        members.integer("version", version, 1);
        if (version == 0) {
            return std::format("the {} has no format version", kind);
        }
        if (version > project_format_version) {
            return std::format("the {} was saved by a newer version of the program (format "
                               "{}, and this one reads up to {})",
                               kind, version, project_format_version);
        }
        return {};
    }

    /// Returns why the file is rejected, or nothing.
    std::string read(const JsonValue& root) {
        Members members(root, "project", issues_);
        if (auto error = check_format(members, "project"); !error.empty()) {
            return error;
        }
        // Once there is a version 2, convert older files here, and in run_module().

        members.text("name", project_.name);
        // The engine divides by these two.
        members.integer("bpm", project_.bpm, 1, 65535);
        members.integer("ticks_per_line", project_.ticks_per_line, 1, 65535);
        std::string delays = "exact";
        members.text("delays", delays);
        project_.whole_tick_delays = delays == "ticks";
        if (!project_.whole_tick_delays && delays != "exact") {
            members.bad("delays");
        }
        members.integer("restart_line", project_.restart_line);
        members.integer("global_volume", project_.global_volume);
        members.integer("grid_beat", project_.grid_beat, 1, core::Project::max_grid);
        members.integer("grid_bar", project_.grid_bar, 0, core::Project::max_grid);
        members.integer("sync", project_.sync);
        members.integer("flags", project_.flags);
        members.integer("sunvox_version", project_.version);
        members.integer("sunvox_base_version", project_.base_version);
        const auto modules = members.array("modules");
        const auto patterns = members.array("patterns");
        if (modules.size() > SunvoxLimits::slots || patterns.size() > SunvoxLimits::slots) {
            return "the file has too many patterns or modules";
        }
        for (const auto& value : modules) {
            auto& module = project_.modules.emplace_back();
            if (value.kind != JsonValue::Kind::null) {
                module = read_module(value, std::format("module {}", project_.modules.size() - 1));
            }
        }
        for (const auto& value : patterns) {
            auto& slot = project_.patterns.emplace_back();
            if (value.kind != JsonValue::Kind::null) {
                slot = read_slot(value, std::format("pattern {}", project_.patterns.size() - 1));
            }
        }
        if (too_many_events_) {
            return "the file has too many pattern events";
        }
        read_chunks(members, project_.foreign);
        members.keep_rest(project_.foreign_members);
        return {};
    }

    Module read_module(const JsonValue& value, std::string where) {
        Members members(value, std::move(where), issues_);
        Module module;
        members.text("type", module.type);
        members.text("name", module.name);
        members.integer("flags", module.flags);
        members.integer("finetune", module.finetune);
        members.integer("relative_note", module.relative_note);
        members.integer("x", module.x);
        members.integer("y", module.y);
        members.integer("layer", module.layer);
        members.integer("scale", module.scale);
        module.color = members.color("color");
        read_picture(members, module);
        members.integers("inputs", module.inputs);
        members.integers("input_ports", module.input_ports);
        members.integers("input_targets", module.input_targets);
        members.integers("controllers", module.controllers);
        read_midi_notes(members, module);
        read_midi_output(members, module.midi_output);
        read_midi_controls(members, module);
        members.integer("data_slots", module.data_slots);
        for (const auto& element : members.array("data")) {
            Members block(element, members.where() + " data", issues_);
            core::ModuleData data;
            block.integer("index", data.index);
            block.integer("flags", data.flags);
            block.integer("sample_rate", data.sample_rate);
            data.bytes = read_data(block);
            block.report_rest();
            module.data.push_back(std::move(data));
        }
        read_chunks(members, module.foreign);
        members.keep_rest(module.foreign_members);
        if (module.type.empty()) {
            if ((module.flags & Module::flag_output) == 0) {
                issues_.damaged(members.where() + " has no type", 0);
            }
        } else if (!is_planned_module(module.type)) {
            issues_.add(IssueKind::unsupported,
                        std::format("module type '{}'", printable(module.type)), 0);
        }
        return module;
    }

    static void read_picture(Members& members, Module& module) {
        std::string name;
        members.text("picture", name);
        const auto known = std::ranges::find(core::module_picture_names, name);
        if (known != core::module_picture_names.end()) {
            module.picture =
                static_cast<core::ModulePicture>(known - core::module_picture_names.begin());
        } else if (!name.empty()) {
            members.bad("picture");
        }
    }

    static void read_midi_notes(Members& members, Module& module) {
        using When = core::MidiNotes::When;
        std::string when = "selected";
        members.text("midi_notes", when);
        if (when == "always") {
            module.midi_notes.when = When::always;
        } else if (when == "never") {
            module.midi_notes.when = When::never;
        } else if (when != "selected") {
            members.bad("midi_notes");
        }
        members.integer("midi_channel", module.midi_notes.channel, core::MidiNotes::any_channel,
                        core::MidiNotes::channels);
    }

    static void read_midi_output(Members& members, core::MidiOutput& output) {
        using core::MidiOutput;
        members.text("midi_out", output.port);
        members.integer("midi_out_channel", output.channel, 1, MidiOutput::channels);
        members.integer("midi_out_bank", output.bank, MidiOutput::none, MidiOutput::highest_bank);
        members.integer("midi_out_program", output.program, MidiOutput::none,
                        MidiOutput::highest_program);
    }

    void read_midi_controls(Members& parent, Module& module) {
        std::array<bool, 256> taken{};
        for (const auto& element : parent.array("midi_controls")) {
            Members members(element, parent.where() + " MIDI", issues_);
            core::MidiControl control;
            members.integer("controller", control.controller);
            members.integer("channel", control.channel, 0, core::MidiControl::channels);
            members.integer("number", control.number, 0, core::MidiControl::highest_number);
            members.integer("first", control.first);
            members.integer("last", control.last);
            members.report_rest();
            if (!control.valid() || std::exchange(taken[control.controller], true)) {
                members.bad("controller");
                continue;
            }
            module.midi_controls.push_back(control);
        }
    }

    PatternSlot read_slot(const JsonValue& value, std::string where) {
        Members members(value, std::move(where), issues_);
        PatternSlot slot;
        members.integer("x", slot.x);
        members.integer("y", slot.y);
        members.integer("flags", slot.flags);
        const auto* clone = members.take("clone_of");
        const auto* pattern = members.take("pattern");
        if (pattern != nullptr) {
            slot.content = read_pattern(*pattern, members.where());
            if (clone != nullptr) {
                members.bad("clone_of"); // It can't be both.
            }
        } else if (clone != nullptr) {
            core::PatternClone content{-1};
            members.integer("clone_of", content.source);
            slot.content = content;
        }
        read_chunks(members, slot.foreign);
        members.keep_rest(slot.foreign_members);
        return slot;
    }

    Pattern read_pattern(const JsonValue& value, const std::string& where) {
        Members members(value, where, issues_);
        Pattern pattern;
        members.text("name", pattern.name);
        members.integer("tracks", pattern.tracks, 0, SunvoxLimits::tracks);
        members.integer("lines", pattern.lines, 0, SunvoxLimits::lines);
        members.integer("height", pattern.height);
        members.integer("appearance", pattern.appearance);
        pattern.foreground = members.color("foreground").value_or(pattern.foreground);
        pattern.background = members.color("background").value_or(pattern.background);
        if (const auto* icon = members.take("icon")) {
            const auto text = icon->as_string();
            const auto bytes = text ? parse_hex(*text) : std::nullopt;
            if (bytes && bytes->size() == 32) {
                std::ranges::copy(*bytes, pattern.icon.emplace().begin());
            } else {
                members.bad("icon");
            }
        }
        const auto cells = std::int64_t{pattern.tracks} * pattern.lines;
        auto stored = cells;
        members.integer("stored_events", stored, 0, cells);
        const auto events = members.array("events");
        members.report_rest();
        // Empty events take no space in the file, so its size doesn't limit them.
        events_ += static_cast<std::uint64_t>(stored);
        if (events_ > ProjectLimits::events) {
            too_many_events_ = true;
            return pattern;
        }
        pattern.events.resize(static_cast<std::size_t>(stored));
        for (const auto& event : events) {
            if (!read_event(event, pattern)) {
                members.bad("events");
            }
        }
        return pattern;
    }

    /// "line track note velocity module controller effect value", in decimal.
    static bool read_event(const JsonValue& value, Pattern& pattern) {
        const auto text = value.as_string();
        if (!text) {
            return false;
        }
        constexpr std::array<std::uint32_t, 8> highest{
            SunvoxLimits::lines, SunvoxLimits::tracks, 0xFF, 0xFF, 0xFFFF, 0xFF, 0xFF, 0xFFFF};
        std::array<std::uint32_t, 8> numbers{};
        const char* position = text->data();
        const char* const end = position + text->size();
        for (std::size_t i = 0; i < numbers.size(); ++i) {
            if (i > 0 && (position == end || *position++ != ' ')) {
                return false;
            }
            const auto result = std::from_chars(position, end, numbers[i]);
            if (result.ec != std::errc{} || numbers[i] > highest[i]) {
                return false;
            }
            position = result.ptr;
        }
        const auto index = std::uint64_t{numbers[0]} * pattern.tracks + numbers[1];
        if (position != end || numbers[1] >= pattern.tracks || index >= pattern.events.size()) {
            return false;
        }
        auto& event = pattern.events[static_cast<std::size_t>(index)];
        if (event != core::NoteEvent{}) {
            return false; // The cell is taken.
        }
        event.note = static_cast<std::uint8_t>(numbers[2]);
        event.velocity = static_cast<std::uint8_t>(numbers[3]);
        event.module = static_cast<std::uint16_t>(numbers[4]);
        event.controller = static_cast<std::uint8_t>(numbers[5]);
        event.effect = static_cast<std::uint8_t>(numbers[6]);
        event.value = static_cast<std::uint16_t>(numbers[7]);
        return true;
    }

    void read_chunks(Members& parent, std::vector<core::ForeignChunk>& out) {
        for (const auto& element : parent.array("sunvox_chunks")) {
            Members members(element, parent.where() + " chunk", issues_);
            core::ForeignChunk chunk;
            std::string id;
            members.text("id", id);
            chunk.data = read_data(members);
            members.report_rest();
            if (id.size() != chunk.id.size()) {
                members.bad("id");
                continue;
            }
            std::ranges::copy(id, chunk.id.begin());
            out.push_back(std::move(chunk));
        }
    }

    /// Data is either in the object itself or in a file that nothing else refers to.
    std::vector<std::byte> read_data(Members& members) {
        if (const auto* hex = members.take("hex")) {
            const auto text = hex->as_string();
            if (auto bytes = text ? parse_hex(*text) : std::nullopt) {
                return std::move(*bytes);
            }
            members.bad("hex");
            return {};
        }
        std::string path;
        members.text("file", path);
        const auto file = files_.find(path);
        if (file == files_.end()) {
            issues_.damaged(std::format("{}: missing file '{}'", members.where(), printable(path)),
                            0);
            return {};
        }
        auto bytes = read_zip_entry(*file->second);
        files_.erase(file);
        if (!bytes) {
            issues_.damaged(std::format("damaged file '{}'", printable(path)), 0);
            return {};
        }
        return std::move(*bytes);
    }

    /// Keeps the files that nothing refers to, in the archive's order.
    void keep_files() {
        for (const auto& entry : contents_.entries) {
            if (!files_.contains(entry.path)) {
                continue;
            }
            const auto path = printable(entry.path);
            auto bytes = is_safe_path(entry.path) ? read_zip_entry(entry) : std::nullopt;
            if (!bytes) {
                issues_.damaged(std::format("unusable file '{}' is left out", path), 0);
                continue;
            }
            project_.foreign_files.push_back({entry.path, std::move(*bytes)});
            issues_.add(IssueKind::unknown, std::format("unknown file '{}'", path), 0);
        }
    }

    ZipContents contents_;
    std::vector<std::byte> text_; ///< The JSON file. `json_` points into it.
    JsonResult json_;
    Project project_;
    IssueList issues_;
    std::map<std::string, const ZipEntry*, std::less<>> files_; ///< Not referred to so far.
    std::uint64_t events_ = 0;
    bool too_many_events_ = false;
};

} // namespace

bool is_project_file(std::span<const std::byte> file) noexcept {
    constexpr std::array magic{std::byte{'P'}, std::byte{'K'}, std::byte{3}, std::byte{4}};
    return file.size() >= magic.size() && std::ranges::equal(file.first(magic.size()), magic);
}

ImportResult<Project> read_project(std::span<const std::byte> file, std::uint32_t levels) {
    return ProjectReader().run(file, levels);
}

ImportResult<Project> read_song(std::span<const std::byte> file, std::uint32_t levels) {
    return is_project_file(file) ? read_project(file, levels) : import_sunvox(file, levels);
}

ImportResult<Module> read_module(std::span<const std::byte> file, std::uint32_t levels) {
    ImportResult<Module> result;
    if (is_project_file(file)) {
        result = ProjectReader().run_module(file, levels);
    } else {
        auto imported = import_sunsynth(file);
        result = {std::nullopt, std::move(imported.error), std::move(imported.issues)};
        if (imported.value) {
            result.value = std::move(imported.value->module);
        }
    }
    if (result.value) { // Links belong to the song that it comes from.
        result.value->inputs.clear();
        result.value->input_ports.clear();
        result.value->input_targets.clear();
    }
    return result;
}

} // namespace tracker::formats
