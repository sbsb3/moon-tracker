#include "editor/make_metamodule.h"

#include "core/edit.h"
#include "core/links.h"
#include "core/metamodule.h"
#include "editor/control_targets.h"
#include "editor/metamodule.h"
#include "editor/module_tools.h"
#include "editor/module_types.h"
#include "formats/project_file.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <variant>
#include <vector>

namespace tracker::editor {

namespace {

namespace meta = core::metamodule;
using core::NoteEvent;
using core::OutputLink;

constexpr std::uint32_t unity_volume = 256;
constexpr std::size_t max_input_module = 256;
constexpr std::int32_t output_distance = 192; ///< From the modules to the output inside.
constexpr std::int32_t output_position = 512;
constexpr std::uint8_t slide_to_note = 0x03;

/// How many songs are inside each other in a module: 0 for one without a song.
std::uint32_t depth_of(const core::Module& module, std::uint32_t limit) {
    if (limit == 0 || meta::find_song(module) == nullptr) {
        return 0;
    }
    std::uint32_t deepest = 0;
    if (const auto song = read_song_inside(module)) {
        for (const auto& inner : song->modules) {
            deepest = std::max(deepest, inner ? depth_of(*inner, limit - 1) : 0);
        }
    }
    return deepest + 1;
}

/// Whether a module treats each of its outputs differently.
bool uses_ports(const core::Module& module) {
    return module.type == multictl_type || module.type == "MultiSynth";
}

bool is_new_note(const NoteEvent& event) {
    return (event.note != 0 && event.note <= core::highest_note) ||
           event.note == NoteEvent::set_pitch;
}

/// Whether the module of the cell gets a note, or something that belongs to its note.
bool plays_module(const NoteEvent& event) {
    constexpr std::uint8_t relative_offset = 0x07;
    constexpr std::uint8_t sample_offset = 0x09;
    constexpr std::uint8_t first_copy = 0x24; // Notes from other cells.
    constexpr std::uint8_t last_copy = 0x29;
    return is_new_note(event) || event.effect == relative_offset || event.effect == sample_offset ||
           (event.effect >= first_copy && event.effect <= last_copy);
}

/// Whether the cell changes a module as a whole: its flags, its tuning, or that it falls silent.
bool changes_module(const NoteEvent& event) {
    constexpr std::uint8_t set_flags = 0x13;
    constexpr std::uint8_t set_tuning = 0x15;
    return event.note == NoteEvent::stop_module ||
           (event.effect >= set_flags && event.effect <= set_tuning);
}

class Maker {
public:
    Maker(core::Project& project, std::span<const std::size_t> slots, std::size_t songs_outside)
        : project_(project), songs_outside_(songs_outside) {
        for (const auto slot : slots) {
            if (slot != 0 && slot < project.modules.size() && project.modules[slot]) {
                slots_.push_back(slot);
            }
        }
        std::ranges::sort(slots_);
        slots_.erase(std::ranges::unique(slots_).begin(), slots_.end());
    }

    MadeMetaModule make() {
        if (slots_.empty()) {
            return {{}, "Select the modules that should go into a MetaModule"};
        }
        for (const auto& module : project_.modules) {
            if (module && (module->flags & core::Module::flag_solo) != 0) {
                return {{}, "Turn off solo first: it can't reach into a MetaModule"};
            }
        }
        for (const auto slot : slots_) {
            // The outer song and the new one come on top.
            if (depth_of(module(slot), meta::max_songs) + 2 + songs_outside_ > meta::max_songs) {
                return {{}, "Too many songs would be inside each other"};
            }
        }
        for (const auto& link : core::output_links(project_)) {
            if (inside(link.from) != inside(link.to)) {
                (inside(link.to) ? entries_ : exits_).push_back(link);
            }
        }
        read_patterns();
        read_midi_controls();
        for (const auto check : {&Maker::check_targets, &Maker::check_loop, &Maker::check_input,
                                 &Maker::check_output, &Maker::check_controls}) {
            if (auto problem = (this->*check)(); !problem.empty()) {
                return {{}, std::move(problem)};
            }
        }
        core::Module made;
        if (auto problem = fill(made); !problem.empty()) {
            return {{}, std::move(problem)};
        }
        const auto slot = input_.value_or(slots_.front());
        // Nothing has changed up to here, and nothing can go wrong from here on.
        change_patterns(slot);
        replace(slot, std::move(made));
        return {slot, warnings()};
    }

private:
    struct Control {
        std::size_t module = 0;
        std::uint8_t number = 0;

        auto operator<=>(const Control&) const = default;
    };

    [[nodiscard]] bool inside(std::size_t slot) const {
        return std::ranges::binary_search(slots_, slot);
    }
    [[nodiscard]] const core::Module& module(std::size_t slot) const {
        return *project_.modules[slot];
    }
    [[nodiscard]] std::string label(std::size_t slot) const {
        return std::format("{:02X} {}", slot, module(slot).name);
    }

    /// Calls the function with every cell and the slot of the module that it goes to, if one of
    /// ours is meant. Without a number in the cell that is the module that played last.
    template <typename Function> void for_each_cell(Function function) {
        for (auto& slot : project_.patterns) {
            auto* const pattern = std::get_if<core::Pattern>(&slot.content);
            if (pattern == nullptr || pattern->tracks == 0) {
                continue;
            }
            const std::size_t tracks = pattern->tracks;
            std::vector<std::optional<std::size_t>> playing(tracks);
            std::size_t owner = 0; // "Previous track" gives the cell to a track further left.
            for (std::size_t i = 0; i < pattern->events.size(); ++i) {
                auto& event = pattern->events[i];
                const auto track = i % tracks;
                if (event.note != NoteEvent::previous_track || track == 0) {
                    owner = track;
                }
                const auto before = event; // The function may change it.
                const auto target = event.module != 0
                                        ? std::optional<std::size_t>(event.module - 1U)
                                        : playing[owner];
                if (target && inside(*target)) {
                    function(event, *target);
                } else if (!target && before.controller != 0 && project_.has_supertracks()) {
                    unknown_target_ = true;
                }
                const bool slides = before.effect == slide_to_note && before.controller == 0;
                if (is_new_note(before) && !slides && before.module != 0 &&
                    project_.has_module(before.module - 1)) {
                    playing[owner] = before.module - 1U;
                }
            }
        }
    }

    void read_patterns() {
        std::map<std::size_t, std::optional<ModuleType>> types;
        for_each_cell([&](NoteEvent& event, std::size_t slot) {
            if (event.module != 0 && plays_module(event)) {
                receivers_.insert(slot);
            }
            whole_module_ = whole_module_ || changes_module(event);
            if (event.controller == 0) {
                return;
            }
            controls_.insert({slot, event.controller});
            auto& type = types.try_emplace(slot).first->second;
            type = type ? std::move(type) : module_type_of(module(slot));
            if (!type) {
                return;
            }
            const auto info = std::ranges::find(type->controllers, event.controller,
                                                &modules::ControllerInfo::sunvox_number);
            if (info != type->controllers.end()) {
                option_ = option_ || info->option.count != 0;
                single_notes_ = single_notes_ || (info->scope == modules::Scope::voice &&
                                                  (event.module == 0 || event.note != 0));
            }
        });
    }

    /// MIDI controllers can't reach into the song either.
    void read_midi_controls() {
        for (const auto slot : slots_) {
            if (module(slot).midi_controls.empty()) {
                continue;
            }
            const auto type = module_type_of(module(slot));
            for (const auto& control : module(slot).midi_controls) {
                if (type && std::ranges::any_of(type->controllers, [&](const auto& info) {
                        return takes_midi(info) && info.sunvox_number == control.controller;
                    })) {
                    controls_.insert({slot, control.controller});
                    midi_controls_.emplace_back(slot, control);
                }
            }
        }
    }

    /// The number that a controller of a module inside gets.
    [[nodiscard]] std::uint8_t number_of(const Control& control) const {
        const auto place = std::distance(controls_.begin(), controls_.find(control));
        return static_cast<std::uint8_t>(meta::fixed_controllers + static_cast<std::size_t>(place) +
                                         1);
    }

    /// Finds the module that gets everything from outside.
    std::string check_input() {
        for (const auto& link : entries_) {
            receivers_.insert(link.to);
            const auto* const type = find_module_type(module(link.from).type);
            if (type != nullptr && type->descriptor->sends_events &&
                !type->descriptor->sends_notes) {
                return std::format("Select {} too: it changes a controller by its number, which "
                                   "would be another one afterwards",
                                   label(link.from));
            }
            if (const auto* const to = find_module_type(module(link.to).type);
                to != nullptr && to->descriptor->separate_inputs) {
                return std::format("Select what leads to {} too: it tells its inputs apart",
                                   label(link.to));
            }
        }
        if (receivers_.size() > 1) {
            return std::format("Only one module inside can get notes and sound, but {} and {} do",
                               label(*receivers_.begin()), label(*std::next(receivers_.begin())));
        }
        if (!receivers_.empty()) {
            input_ = *receivers_.begin();
        }
        if (place_of(input_.value_or(slots_.front())) > max_input_module) {
            return "Too many modules are selected";
        }
        return {};
    }

    std::string check_output() {
        // Links are sorted by where they come from.
        std::map<std::uint32_t, std::vector<std::uint32_t>> targets;
        for (const auto& link : exits_) {
            targets[link.from].push_back(link.to);
        }
        for (auto& [from, to] : targets) {
            std::ranges::sort(to);
            if (to != targets.begin()->second) {
                return std::format("A MetaModule has one output, but {} and {} lead to different "
                                   "modules",
                                   label(targets.begin()->first), label(from));
            }
            if (to.size() > 1 && uses_ports(module(from))) {
                return std::format("Select the modules that {} leads to as well: it treats each "
                                   "of them differently",
                                   label(from));
            }
            for (const auto receiver : to) {
                const auto* const type = find_module_type(module(receiver).type);
                if (targets.size() > 1 && type != nullptr && type->descriptor->separate_inputs) {
                    return std::format("Select {} too: it tells its inputs apart", label(receiver));
                }
            }
        }
        return {};
    }

    /// A link to a controller can't reach into the song, and one from there has no place either.
    std::string check_targets() {
        for (const auto& links : {entries_, exits_}) {
            for (const auto& link : links) {
                if (link.target != 0) {
                    return std::format("Select both {} and {}, or neither: one moves a controller "
                                       "of the other",
                                       label(link.from), label(link.to));
                }
            }
        }
        return {};
    }

    /// The new module must not get what it sends itself.
    std::string check_loop() {
        for (const auto& links : {entries_, exits_}) {
            for (const auto& link : links) {
                if (core::delays_sound(module(link.from), module(link.to))) {
                    return std::format("Select both {} and {}, or neither: they work as a pair",
                                       label(link.from), label(link.to));
                }
            }
        }
        std::vector<bool> reached(project_.modules.size());
        std::vector<std::size_t> open;
        const auto reach = [&](std::size_t slot) {
            if (!inside(slot) && !reached[slot]) {
                reached[slot] = true;
                open.push_back(slot);
            }
        };
        for (const auto& link : exits_) {
            reach(link.to);
        }
        std::multimap<std::size_t, std::size_t> outside;
        for (const auto& link : core::output_links(project_)) {
            if (link.target != 0 || !core::delays_sound(module(link.from), module(link.to))) {
                outside.emplace(link.from, link.to);
            }
        }
        while (!open.empty()) {
            const auto [first, last] = outside.equal_range(open.back());
            open.pop_back();
            for (auto link = first; link != last; ++link) {
                reach(link->second);
            }
        }
        for (const auto& link : entries_) {
            if (reached[link.from]) {
                return std::format("Select {} too: it lies between the selected modules",
                                   label(link.from));
            }
        }
        return {};
    }

    std::string check_controls() {
        if (option_) {
            return "A pattern changes an option of a module, which isn't possible from outside";
        }
        if (controls_.size() > meta::max_user_controllers) {
            return std::format(
                "Patterns and MIDI change {} controllers, but a MetaModule has room for {}",
                controls_.size(), meta::max_user_controllers);
        }
        return {};
    }

    /// The slot of a module in the song inside.
    [[nodiscard]] std::size_t place_of(std::size_t slot) const {
        return static_cast<std::size_t>(std::ranges::lower_bound(slots_, slot) - slots_.begin()) +
               1;
    }

    [[nodiscard]] core::Project song_inside() const {
        core::Project song;
        song.version = project_.version;
        song.base_version = project_.base_version;
        song.bpm = project_.bpm;
        song.ticks_per_line = project_.ticks_per_line;
        song.whole_tick_delays = project_.whole_tick_delays;
        song.global_volume = unity_volume;
        song.modules.emplace_back(make_project().modules.front());
        auto& output = *song.modules.front();
        output.inputs.clear();
        output.input_ports.clear();
        output.x = output_position;
        output.y = output_position;

        std::int32_t right = module(slots_.front()).x;
        std::int64_t height = 0;
        for (const auto slot : slots_) {
            right = std::max(right, module(slot).x);
            height += module(slot).y;
        }
        const auto distance = [](std::int64_t value) {
            constexpr std::int64_t farthest = core::EditLimits::position;
            return static_cast<std::int32_t>(std::clamp(value, -farthest, farthest));
        };
        // In the order of `slots_`, from slot 1 on: see place_of().
        static_cast<void>(core::paste_modules(
            song, core::copy_modules(project_, slots_),
            distance(std::int64_t{output_position} - output_distance - right),
            distance(output_position - height / static_cast<std::int64_t>(slots_.size()))));
        for (std::size_t i = 0; i < exits_.size(); ++i) {
            if (i == 0 || exits_[i].from != exits_[i - 1].from) {
                song.modules.front()->inputs.push_back(
                    static_cast<std::int32_t>(place_of(exits_[i].from)));
                song.modules.front()->input_ports.push_back(
                    static_cast<std::int32_t>(exits_[i].port));
            }
        }
        return song;
    }

    std::string fill(core::Module& made) const {
        auto file = formats::write_project(song_inside());
        if (!file.error.empty()) {
            return file.error;
        }
        made = make_module(*find_module_type(meta::type));
        if (auto problem = write_song_inside(made, std::move(file.bytes)); !problem.empty()) {
            return problem;
        }
        const bool several = std::ranges::any_of(controls_, [&](const Control& control) {
            return control.module != controls_.begin()->module;
        });
        std::vector<UserController> users;
        for (const auto& control : controls_) {
            UserController user{
                {}, static_cast<std::uint32_t>(place_of(control.module)), control.number};
            if (const auto type = several ? module_type_of(module(control.module)) : std::nullopt) {
                const auto info = std::ranges::find(type->controllers, control.number,
                                                    &modules::ControllerInfo::sunvox_number);
                if (info != type->controllers.end()) {
                    user.name = std::format("{}: {}", module(control.module).name, info->name);
                }
            }
            users.push_back(std::move(user));
        }
        write_user_controllers(made, users);
        const auto type = module_type_of(made);
        for (const auto& info : type->controllers) {
            if (info.id == "auto_tempo") {
                set_controller(made, *type, info, 1);
            } else if (info.id == "input_module") {
                set_controller(
                    made, *type, info,
                    static_cast<std::int32_t>(place_of(input_.value_or(slots_.front()))));
            }
        }
        // MIDI doesn't reach into the song. The module that gets the notes stands for the others.
        made.midi_notes = module(input_.value_or(slots_.front())).midi_notes;
        for (auto [slot, control] : midi_controls_) {
            control.controller = number_of({slot, control.controller});
            made.midi_controls.push_back(control);
        }
        std::int64_t x = 0;
        std::int64_t y = 0;
        for (const auto slot : slots_) {
            x += module(slot).x;
            y += module(slot).y;
        }
        const auto count = static_cast<std::int64_t>(slots_.size());
        made.x = static_cast<std::int32_t>(x / count);
        made.y = static_cast<std::int32_t>(y / count);
        made.layer = module(slots_.front()).layer;
        return {};
    }

    void change_patterns(std::size_t slot) {
        for_each_cell([&](NoteEvent& event, std::size_t target) {
            if (event.controller != 0) {
                event.controller = number_of({target, event.controller});
            }
            if (event.module != 0) {
                event.module = static_cast<std::uint16_t>(slot + 1);
            }
        });
    }

    /// Puts the new module into a slot, in the place of all others.
    void replace(std::size_t slot, core::Module made) {
        std::ranges::sort(entries_, {}, &OutputLink::input);
        for (const auto& link : entries_) {
            made.inputs.push_back(static_cast<std::int32_t>(link.from));
            made.input_ports.push_back(static_cast<std::int32_t>(link.port));
        }
        core::remove_modules(project_, slots_); // Fixes the ports of the other senders.
        project_.modules[slot] = std::move(made);
        std::int32_t port = 0;
        for (const auto& link : exits_) {
            if (link.from != exits_.front().from) {
                break; // The others lead to the same modules.
            }
            auto& receiver = *project_.modules[link.to];
            receiver.inputs[link.input] = static_cast<std::int32_t>(slot);
            receiver.input_ports.resize(receiver.inputs.size());
            receiver.input_ports[link.input] = port++;
        }
    }

    [[nodiscard]] std::string warnings() const {
        std::string text;
        const auto add = [&](bool applies, std::string_view warning) {
            if (applies) {
                text += (text.empty() ? "" : ". ");
                text += warning;
            }
        };
        add(single_notes_, "Controller changes for single notes now apply to all notes");
        add(whole_module_,
            "Patterns stop, tune or mute one of the modules, which now concerns the MetaModule");
        add(unknown_target_, "Controllers at the start of patterns, without a module number, may "
                             "have to be changed");
        return text;
    }

    core::Project& project_;
    std::size_t songs_outside_ = 0;
    std::vector<std::size_t> slots_;  ///< Sorted.
    std::vector<OutputLink> entries_; ///< Links from outside.
    std::vector<OutputLink> exits_;   ///< Links to outside, sorted by where they come from.
    std::set<std::size_t> receivers_; ///< Of notes and sound from outside.
    std::optional<std::size_t> input_;
    /// Those that patterns and MIDI change. Their order is that of users.
    std::set<Control> controls_;
    std::vector<std::pair<std::size_t, core::MidiControl>> midi_controls_; ///< With their slots.
    bool option_ = false;
    bool single_notes_ = false;
    bool whole_module_ = false;
    bool unknown_target_ = false;
};

} // namespace

MadeMetaModule make_metamodule(core::Project& project, std::span<const std::size_t> slots,
                               std::size_t songs_outside) {
    return Maker(project, slots, songs_outside).make();
}

} // namespace tracker::editor
