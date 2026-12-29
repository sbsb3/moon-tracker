#include "core/edit.h"

#include "core/links.h"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <utility>

namespace tracker::core {

namespace {

constexpr std::uint32_t silence_flags = PatternSlot::flag_mute | PatternSlot::flag_solo;

enum Effect : std::uint8_t {
    slide_to_note = 0x03,
    cut = 0x1C,
    delay = 0x1D,
    note_from_line = 0x24,
    note_from_lines = 0x25,
    note_from_first_track = 0x28,
    note_from_lines_of_first_track = 0x29,
    set_jump_mode = 0x32,
    rotate_track = 0x39, ///< The first of those that change whole tracks, or read some lines.
    write_random = 0x3D, ///< The last one.
    first_line_delay = 0x40,
    last_line_delay = 0x5F,
};

/// What becomes of the notes that sound when a pattern is split before a line.
struct Crossing {
    bool any = false;       ///< Some sound on over the cut.
    bool all_ended = false; ///< The rest of the pattern ends all of them.
};

Crossing notes_across(const Pattern& pattern, std::uint32_t cut_line) {
    const auto starts = [](const NoteEvent& event) {
        const bool pitch = event.note == NoteEvent::set_pitch && event.module != 0;
        return ((event.note > 0 && event.note < NoteEvent::note_off) || pitch) &&
               event.effect != slide_to_note;
    };
    const auto ends_all = [](const NoteEvent& event) {
        return event.note == NoteEvent::all_notes_off || event.note == NoteEvent::stop_all;
    };
    std::vector<bool> held(pattern.tracks);
    for (std::uint32_t line = 0; line < cut_line; ++line) {
        for (std::uint32_t track = 0; track < pattern.tracks; ++track) {
            const auto event = pattern.event_at(track, line);
            if (starts(event)) {
                held[track] = true;
            } else if (event.note == NoteEvent::note_off) {
                held[track] = false;
            } else if (ends_all(event)) {
                held.assign(held.size(), false);
            }
            if (event.effect == cut && event.value >> 8U != 0x10) {
                held[track] = false;
            }
        }
    }
    Crossing result{.any = false, .all_ended = true};
    for (std::uint32_t track = 0; track < pattern.tracks; ++track) {
        if (!held[track]) {
            continue;
        }
        const auto ends = [&](const NoteEvent& event) {
            return starts(event) || event.note == NoteEvent::note_off;
        };
        const auto first = pattern.event_at(track, cut_line);
        const bool late = first.effect == delay ||
                          (first.effect > first_line_delay && first.effect <= last_line_delay);
        if (ends(first) && !late) {
            continue; // At the cut itself.
        }
        result.any = true;
        bool ended = false;
        for (auto line = cut_line; line < pattern.lines && !ended; ++line) {
            ended = ends(pattern.event_at(track, line));
        }
        result.all_ended = result.all_ended && ended;
    }
    return result;
}

/// Whether effects refer to lines by their place in the pattern, or depend on its length.
bool names_lines(const Pattern& pattern) {
    return std::ranges::any_of(pattern.events, [](const NoteEvent& event) {
        const auto mode = event.value & 0xFFU;
        return event.effect == note_from_line || event.effect == note_from_lines ||
               event.effect == note_from_first_track ||
               event.effect == note_from_lines_of_first_track ||
               (event.effect >= rotate_track && event.effect <= write_random) ||
               (event.effect == set_jump_mode && (mode == 1 || mode == 2));
    });
}

bool keeps_notes(const Project& project, const Pattern& pattern) {
    return project.has_supertracks() && (pattern.appearance & Pattern::flag_keep_notes) != 0;
}

/// Whether sound or a value can get from one module to another at once, without a pair of Feedback
/// modules.
bool reaches(const Project& project, std::size_t from, std::size_t to) {
    std::vector<bool> seen(project.modules.size());
    std::vector<std::size_t> open{to};
    seen[to] = true;
    while (!open.empty()) {
        const auto slot = open.back();
        open.pop_back();
        if (slot == from) {
            return true;
        }
        const auto& module = *project.modules[slot];
        for (std::size_t i = 0; i < module.inputs.size(); ++i) {
            const auto input = module.inputs[i];
            if (project.has_module(input) && !seen[static_cast<std::size_t>(input)] &&
                (link_target(module, i) != 0 ||
                 !delays_sound(*project.modules[static_cast<std::size_t>(input)], module))) {
                seen[static_cast<std::size_t>(input)] = true;
                open.push_back(static_cast<std::size_t>(input));
            }
        }
    }
    return false;
}

std::optional<std::size_t> place(Project& project, PatternSlot slot) {
    const auto empty = std::ranges::find_if(project.patterns, &PatternSlot::empty);
    const auto number = static_cast<std::size_t>(empty - project.patterns.begin());
    if (empty != project.patterns.end()) {
        *empty = std::move(slot);
    } else if (number < EditLimits::slots) {
        project.patterns.push_back(std::move(slot));
    } else {
        return std::nullopt;
    }
    return number;
}

/// Sorted, without duplicates and without those for which `keep` is false.
template <typename Keep>
std::vector<std::size_t> chosen(std::span<const std::size_t> slots, Keep keep) {
    std::vector<std::size_t> result(slots.begin(), slots.end());
    std::ranges::sort(result);
    result.erase(std::ranges::unique(result).begin(), result.end());
    std::erase_if(result, [&](std::size_t slot) { return !keep(slot); });
    return result;
}

std::vector<std::size_t> chosen_patterns(const Project& project,
                                         std::span<const std::size_t> slots) {
    return chosen(slots,
                  [&](std::size_t slot) { return project.pattern_for_slot(slot) != nullptr; });
}

std::vector<std::size_t> chosen_modules(const Project& project,
                                        std::span<const std::size_t> slots) {
    return chosen(slots, [&](std::size_t slot) {
        return slot < project.modules.size() && project.modules[slot].has_value();
    });
}

/// How far a group of objects can move along one axis. One that is too far away already can only
/// come back.
class Range {
public:
    void add(std::int32_t position) {
        low_ = std::min<std::int64_t>(low_, position);
        high_ = std::max<std::int64_t>(high_, position);
    }
    [[nodiscard]] std::int32_t limit(std::int32_t distance) const {
        constexpr std::int64_t farthest = EditLimits::position;
        return static_cast<std::int32_t>(
            std::clamp<std::int64_t>(distance, std::min<std::int64_t>(-farthest - low_, 0),
                                     std::max<std::int64_t>(farthest - high_, 0)));
    }

private:
    std::int64_t low_ = std::numeric_limits<std::int32_t>::max();
    std::int64_t high_ = std::numeric_limits<std::int32_t>::min();
};

/// Moves objects with a position together. False if they stay where they are.
template <typename Object>
bool move_all(const std::vector<Object*>& objects, std::int32_t x, std::int32_t y) {
    if (objects.empty()) {
        return false;
    }
    Range across;
    Range down;
    for (const auto* object : objects) {
        across.add(object->x);
        down.add(object->y);
    }
    x = across.limit(x);
    y = down.limit(y);
    for (auto* object : objects) {
        object->x += x;
        object->y += y;
    }
    return x != 0 || y != 0;
}

bool has_room_for_patterns(const Project& project, std::size_t count) {
    const auto empty =
        static_cast<std::size_t>(std::ranges::count_if(project.patterns, &PatternSlot::empty));
    const auto size = project.patterns.size();
    return count <= empty + (EditLimits::slots - std::min(size, EditLimits::slots));
}

/// The slots of modules that exist, or that a link or an event refers to. The first is the
/// output's.
std::vector<bool> used_module_slots(const Project& project) {
    std::vector<bool> used(std::max<std::size_t>(project.modules.size(), 1));
    used[0] = true;
    for (std::size_t i = 0; i < project.modules.size(); ++i) {
        used[i] = used[i] || project.modules[i].has_value();
        if (project.modules[i]) {
            for (const auto input : project.modules[i]->inputs) {
                if (input >= 0 && static_cast<std::size_t>(input) < used.size()) {
                    used[static_cast<std::size_t>(input)] = true;
                }
            }
        }
    }
    for (const auto& slot : project.patterns) {
        if (const auto* pattern = std::get_if<Pattern>(&slot.content)) {
            for (const auto& event : pattern->events) {
                if (event.module != 0 && event.module <= used.size()) {
                    used[event.module - 1U] = true;
                }
            }
        }
    }
    return used;
}

/// Writes a link into a place among the inputs of a module, or into the first free one.
void write_link(Module& to, std::size_t from, std::int32_t port, std::int32_t target,
                std::optional<std::size_t> place = std::nullopt) {
    const auto index = place.value_or(static_cast<std::size_t>(
        std::ranges::find(to.inputs, Module::no_link) - to.inputs.begin()));
    if (index >= to.inputs.size()) {
        to.inputs.resize(index + 1, Module::no_link);
    }
    if (to.input_ports.size() < to.inputs.size()) {
        to.input_ports.resize(to.inputs.size());
    }
    to.inputs[index] = static_cast<std::int32_t>(from);
    to.input_ports[index] = port;
    if (target != 0 && to.input_targets.size() <= index) {
        to.input_targets.resize(index + 1);
    }
    if (index < to.input_targets.size()) {
        to.input_targets[index] = target;
    }
}

/// Where a link is among the inputs of a module.
std::optional<std::size_t> find_link(const Project& project, std::size_t from, std::size_t to,
                                     std::int32_t target) {
    if (to < project.modules.size() && project.modules[to]) {
        const auto& module = *project.modules[to];
        for (std::size_t i = 0; i < module.inputs.size(); ++i) {
            if (std::cmp_equal(module.inputs[i], from) && link_target(module, i) == target) {
                return i;
            }
        }
    }
    return std::nullopt;
}

/// Where `slot` is in a sorted list.
std::optional<std::size_t> place_in(const std::vector<std::size_t>& slots, std::size_t slot) {
    const auto found = std::ranges::lower_bound(slots, slot);
    return found != slots.end() && *found == slot
               ? std::optional(static_cast<std::size_t>(found - slots.begin()))
               : std::nullopt;
}

} // namespace

Pattern* pattern_for_slot(Project& project, std::size_t slot) {
    return const_cast<Pattern*>(std::as_const(project).pattern_for_slot(slot));
}

std::optional<std::size_t> add_pattern(Project& project, Pattern pattern, std::int32_t x,
                                       std::int32_t y) {
    PatternSlot slot;
    slot.content = std::move(pattern);
    slot.x = x;
    slot.y = y;
    return place(project, std::move(slot));
}

std::optional<std::size_t> clone_pattern(Project& project, std::size_t slot, std::int32_t x,
                                         std::int32_t y) {
    if (project.pattern_for_slot(slot) == nullptr) {
        return std::nullopt;
    }
    const auto* clone = std::get_if<PatternClone>(&project.patterns[slot].content);
    PatternSlot copy;
    copy.content = PatternClone{clone ? clone->source : static_cast<std::int32_t>(slot)};
    copy.flags = PatternSlot::flag_clone | (project.patterns[slot].flags & silence_flags);
    copy.x = x;
    copy.y = y;
    return place(project, std::move(copy));
}

std::optional<std::size_t> slice_pattern(Project& project, std::size_t slot, std::uint32_t line) {
    auto* const pattern = pattern_for_slot(project, slot);
    if (pattern == nullptr || line == 0 || line >= pattern->lines) {
        return std::nullopt;
    }
    std::vector<std::size_t> slots; // The pattern itself comes first, because clones refer to it.
    for (std::size_t i = 0; i < project.patterns.size(); ++i) {
        if (project.pattern_for_slot(i) == pattern) {
            const bool own = std::holds_alternative<Pattern>(project.patterns[i].content);
            slots.insert(own ? slots.begin() : slots.end(), i);
        }
    }
    if (!has_room_for_patterns(project, slots.size())) {
        return std::nullopt;
    }
    auto rest = *pattern;
    if (const auto notes = notes_across(*pattern, line);
        project.has_supertracks() && notes.any && notes.all_ended) {
        pattern->appearance |= Pattern::flag_keep_notes; // The rest will end them.
    }
    rest.lines = pattern->lines - line;
    rest.events = copy_block(*pattern, {0, line, pattern->tracks, pattern->lines - line}).events;
    resize_pattern(*pattern, pattern->tracks, line);
    std::optional<std::size_t> source;
    std::optional<std::size_t> result;
    for (const auto i : slots) {
        PatternSlot next;
        next.x = static_cast<std::int32_t>(std::min<std::int64_t>(
            std::int64_t{project.patterns[i].x} + line, std::numeric_limits<std::int32_t>::max()));
        next.y = project.patterns[i].y;
        next.flags = project.patterns[i].flags;
        if (source) {
            next.content = PatternClone{static_cast<std::int32_t>(*source)};
        } else {
            next.content = std::move(rest);
        }
        const auto added = place(project, std::move(next));
        source = source ? source : added;
        result = i == slot ? added : result;
    }
    return result;
}

bool slice_is_heard(const Project& project, std::size_t slot, std::uint32_t line) {
    const auto* const pattern = project.pattern_for_slot(slot);
    if (pattern == nullptr || line == 0 || line >= pattern->lines) {
        return false;
    }
    const auto notes = notes_across(*pattern, line);
    return names_lines(*pattern) || (notes.any && !keeps_notes(project, *pattern) &&
                                     !(project.has_supertracks() && notes.all_ended));
}

bool detach_clone(Project& project, std::size_t slot) {
    const auto* pattern = project.pattern_for_slot(slot);
    if (pattern == nullptr ||
        !std::holds_alternative<PatternClone>(project.patterns[slot].content)) {
        return false;
    }
    Pattern copy = *pattern;
    project.patterns[slot].content = std::move(copy);
    project.patterns[slot].flags &= ~1U;
    return true;
}

bool remove_pattern(Project& project, std::size_t slot) {
    if (slot >= project.patterns.size() || project.patterns[slot].empty()) {
        return false;
    }
    if (auto* pattern = std::get_if<Pattern>(&project.patterns[slot].content)) {
        std::optional<std::size_t> heir;
        for (std::size_t i = 0; i < project.patterns.size(); ++i) {
            auto* clone = std::get_if<PatternClone>(&project.patterns[i].content);
            if (clone == nullptr || clone->source != static_cast<std::int32_t>(slot)) {
                continue;
            }
            if (heir) {
                clone->source = static_cast<std::int32_t>(*heir);
            } else {
                heir = i;
            }
        }
        if (heir) {
            // Moving first empties `pattern`, but its slot is cleared below anyway.
            project.patterns[*heir].content = std::move(*pattern);
            project.patterns[*heir].flags &= ~1U;
        }
    }
    project.patterns[slot] = {};
    return true;
}

void set_supertracks(Project& project, bool on) {
    project.flags =
        on ? project.flags | Project::flag_supertracks : project.flags & ~Project::flag_supertracks;
}

bool set_keep_notes(Project& project, std::size_t slot, bool on) {
    auto* pattern = pattern_for_slot(project, slot);
    if (pattern == nullptr) {
        return false;
    }
    pattern->appearance = on ? pattern->appearance | Pattern::flag_keep_notes
                             : pattern->appearance & ~Pattern::flag_keep_notes;
    return true;
}

bool move_patterns(Project& project, std::span<const std::size_t> slots, std::int32_t x,
                   std::int32_t y) {
    std::vector<PatternSlot*> objects;
    for (const auto slot : chosen_patterns(project, slots)) {
        objects.push_back(&project.patterns[slot]);
    }
    return move_all(objects, x, y);
}

bool remove_patterns(Project& project, std::span<const std::size_t> slots) {
    const auto patterns = chosen_patterns(project, slots);
    for (const auto slot : patterns) {
        remove_pattern(project, slot);
    }
    return !patterns.empty();
}

bool detach_clones(Project& project, std::span<const std::size_t> slots) {
    bool any = false;
    for (const auto slot : chosen_patterns(project, slots)) {
        any = detach_clone(project, slot) || any;
    }
    return any;
}

std::vector<std::size_t> slice_patterns(Project& project, std::span<const std::size_t> slots,
                                        std::int64_t line) {
    std::vector<std::size_t> added;
    for (const auto slot : chosen_patterns(project, slots)) {
        // Splitting a clone splits the others too, so each is looked at when its turn comes.
        const auto place = line - project.patterns[slot].x;
        if (place > 0 && place < project.pattern_for_slot(slot)->lines) {
            if (const auto part = slice_pattern(project, slot, static_cast<std::uint32_t>(place))) {
                added.push_back(*part);
            }
        }
    }
    return added;
}

bool set_pattern_flag(Project& project, std::span<const std::size_t> slots, std::uint32_t flag,
                      bool on) {
    bool changed = false;
    for (const auto slot : chosen_patterns(project, slots)) {
        auto& flags = project.patterns[slot].flags;
        const auto next = on ? flags | flag : flags & ~flag;
        changed = changed || next != flags;
        flags = next;
    }
    return changed;
}

bool unmute_patterns(Project& project) {
    bool changed = false;
    for (auto& slot : project.patterns) {
        changed = changed || (slot.flags & silence_flags) != 0;
        slot.flags &= ~silence_flags;
    }
    return changed;
}

std::vector<std::size_t> clone_patterns(Project& project, std::span<const std::size_t> slots,
                                        std::int32_t x, std::int32_t y) {
    const auto patterns = chosen_patterns(project, slots);
    std::vector<std::size_t> added;
    if (!has_room_for_patterns(project, patterns.size())) {
        return added;
    }
    Range across;
    Range down;
    for (const auto slot : patterns) {
        across.add(project.patterns[slot].x);
        down.add(project.patterns[slot].y);
    }
    for (const auto slot : patterns) {
        const auto& from = project.patterns[slot];
        added.push_back(
            clone_pattern(project, slot, from.x + across.limit(x), from.y + down.limit(y)).value());
    }
    return added;
}

PatternClip copy_patterns(const Project& project, std::span<const std::size_t> slots) {
    PatternClip clip;
    std::vector<std::size_t> sources; // Of what is in the clip.
    for (const auto slot : chosen_patterns(project, slots)) {
        const auto& from = project.patterns[slot];
        const auto* clone = std::get_if<PatternClone>(&from.content);
        const auto source = clone ? static_cast<std::size_t>(clone->source) : slot;
        const auto known = std::ranges::find(sources, source);
        PatternSlot copy;
        copy.x = from.x;
        copy.y = from.y;
        if (known == sources.end()) {
            copy.content = *project.pattern_for_slot(slot);
            copy.flags = from.flags & ~1U;
        } else {
            copy.content = PatternClone{static_cast<std::int32_t>(known - sources.begin())};
            copy.flags = from.flags | 1U;
        }
        sources.push_back(source); // A later one is never found first.
        clip.patterns.push_back(std::move(copy));
    }
    return clip;
}

std::vector<std::size_t> paste_patterns(Project& project, const PatternClip& clip, std::int32_t x,
                                        std::int32_t y) {
    std::vector<std::size_t> added;
    if (!has_room_for_patterns(project, clip.patterns.size())) {
        return added;
    }
    auto copies = clip.patterns;
    std::vector<PatternSlot*> objects;
    for (auto& copy : copies) {
        objects.push_back(&copy);
    }
    move_all(objects, x, y);
    for (auto& copy : copies) {
        if (auto* clone = std::get_if<PatternClone>(&copy.content)) {
            clone->source =
                static_cast<std::int32_t>(added.at(static_cast<std::size_t>(clone->source)));
        }
        added.push_back(place(project, std::move(copy)).value());
    }
    return added;
}

std::optional<std::size_t> pattern_at(const Project& project, std::int64_t line, std::size_t slot) {
    const std::int64_t from = slot < project.patterns.size() ? project.patterns[slot].y : 0;
    std::optional<std::size_t> best;
    std::int64_t nearest = 0;
    for (std::size_t i = 0; i < project.patterns.size(); ++i) {
        const auto* const pattern = project.pattern_for_slot(i);
        const std::int64_t start = project.patterns[i].x;
        if (pattern == nullptr || line < start || line >= start + pattern->lines) {
            continue;
        }
        const auto distance = std::abs(project.patterns[i].y - from);
        if (i == slot || !best || distance < nearest) {
            best = i;
            nearest = i == slot ? -1 : distance;
        }
    }
    return best;
}

std::int64_t song_end(const Project& project) {
    std::int64_t end = 0;
    for (std::size_t slot = 0; slot < project.patterns.size(); ++slot) {
        if (const auto* pattern = project.pattern_for_slot(slot)) {
            end = std::max(end, std::int64_t{project.patterns[slot].x} + pattern->lines);
        }
    }
    return end;
}

std::optional<std::size_t> add_module(Project& project, Module module) {
    if (project.modules.empty()) {
        project.modules.emplace_back();
    }
    const auto used = used_module_slots(project);
    const auto number = static_cast<std::size_t>(std::ranges::find(used, false) - used.begin());
    if (number < project.modules.size()) {
        project.modules[number] = std::move(module);
    } else if (number + 1 < EditLimits::slots) { // Events store the number plus one.
        project.modules.emplace_back(std::move(module));
    } else {
        return std::nullopt;
    }
    return number;
}

bool remove_module(Project& project, std::size_t slot) {
    if (slot == 0 || slot >= project.modules.size() || !project.modules[slot]) {
        return false;
    }
    for (const auto input : std::vector(project.modules[slot]->inputs)) {
        if (project.has_module(input)) {
            fix_ports(project, static_cast<std::size_t>(input));
        }
    }
    project.modules[slot].reset();
    for (auto& module : project.modules) {
        if (module) {
            std::ranges::replace(module->inputs, static_cast<std::int32_t>(slot), Module::no_link);
        }
    }
    return true;
}

bool connected(const Project& project, std::size_t from, std::size_t to, std::int32_t target) {
    return find_link(project, from, to, target).has_value();
}

bool connect(Project& project, std::size_t from, std::size_t to, std::int32_t target) {
    if (!valid_target(target) || (target != 0 && to == 0)) {
        return false; // The output has no controllers.
    }
    // It has no output of its own either.
    if (from == 0 || from >= project.modules.size() || to >= project.modules.size() ||
        !project.modules[from] || !project.modules[to] || connected(project, from, to, target) ||
        (target == 0 && connected(project, to, from))) {
        return false;
    }
    const bool delayed =
        target == 0 && from != to && delays_sound(*project.modules[from], *project.modules[to]);
    if (!delayed && reaches(project, to, from)) {
        return false;
    }
    fix_ports(project, from);
    write_link(*project.modules[to], from, max_port + 1, target); // The first that is free.
    fix_ports(project, from);
    return true;
}

bool disconnect(Project& project, std::size_t from, std::size_t to, std::int32_t target) {
    if (!connected(project, from, to, target)) {
        return false;
    }
    fix_ports(project, from);
    // A file can contain the same link twice.
    while (const auto place = find_link(project, from, to, target)) {
        project.modules[to]->inputs[*place] = Module::no_link;
    }
    return true;
}

bool move_modules(Project& project, std::span<const std::size_t> slots, std::int32_t x,
                  std::int32_t y) {
    std::vector<Module*> objects;
    for (const auto slot : chosen_modules(project, slots)) {
        objects.push_back(&*project.modules[slot]);
    }
    return move_all(objects, x, y);
}

bool resize_modules(Project& project, std::span<const std::size_t> slots, std::int32_t change) {
    constexpr std::int64_t smallest = EditLimits::smallest_module;
    constexpr std::int64_t largest = EditLimits::largest_module;
    bool any = false;
    for (const auto slot : chosen_modules(project, slots)) {
        auto& scale = project.modules[slot]->scale;
        // A file can contain any size.
        const auto before = std::clamp(std::int64_t{scale}, smallest, largest);
        const auto after =
            static_cast<std::uint32_t>(std::clamp(before + change, smallest, largest));
        any = any || after != scale;
        scale = after;
    }
    return any;
}

bool set_module_color(Project& project, std::span<const std::size_t> slots,
                      const std::optional<Color>& color) {
    bool any = false;
    for (const auto slot : chosen_modules(project, slots)) {
        any = any || project.modules[slot]->color != color;
        project.modules[slot]->color = color;
    }
    return any;
}

bool set_module_layer(Project& project, std::span<const std::size_t> slots, std::int32_t layer) {
    if (layer < 0 || layer >= EditLimits::module_layers) {
        return false;
    }
    bool any = false;
    for (const auto slot : chosen_modules(project, slots)) {
        any = any || project.modules[slot]->layer != layer;
        project.modules[slot]->layer = layer;
    }
    return any;
}

bool set_module_picture(Project& project, std::span<const std::size_t> slots,
                        std::optional<ModulePicture> picture) {
    bool any = false;
    for (const auto slot : chosen_modules(project, slots)) {
        any = any || project.modules[slot]->picture != picture;
        project.modules[slot]->picture = picture;
    }
    return any;
}

bool remove_modules(Project& project, std::span<const std::size_t> slots) {
    bool any = false;
    for (const auto slot : chosen_modules(project, slots)) {
        any = remove_module(project, slot) || any;
    }
    return any;
}

bool detach_modules(Project& project, std::span<const std::size_t> slots) {
    const auto modules = chosen_modules(project, slots);
    std::vector<OutputLink> crossing;
    for (const auto& link : output_links(project)) {
        if (place_in(modules, link.from).has_value() != place_in(modules, link.to).has_value()) {
            crossing.push_back(link);
        }
    }
    std::optional<std::uint32_t> fixed;
    for (const auto& link : crossing) { // Sorted by where they come from.
        if (fixed != link.from) {
            fixed = link.from;
            fix_ports(project, link.from);
        }
    }
    for (const auto& link : crossing) {
        project.modules[link.to]->inputs[link.input] = Module::no_link;
    }
    return !crossing.empty();
}

ModuleClip copy_modules(const Project& project, std::span<const std::size_t> slots) {
    auto modules = chosen_modules(project, slots);
    std::erase(modules, std::size_t{0});
    ModuleClip clip;
    for (const auto slot : modules) {
        auto& copy = clip.modules.emplace_back(*project.modules[slot]);
        std::ranges::fill(copy.inputs, Module::no_link);
        copy.input_ports.assign(copy.inputs.size(), 0);
        copy.input_targets.clear();
    }
    for (const auto& link : output_links(project)) {
        const auto from = place_in(modules, link.from);
        const auto to = place_in(modules, link.to);
        if (from && to) {
            write_link(clip.modules[*to], *from, static_cast<std::int32_t>(link.port), link.target,
                       link.input);
        }
    }
    return clip;
}

std::vector<std::size_t> paste_modules(Project& project, const ModuleClip& clip, std::int32_t x,
                                       std::int32_t y) {
    const auto used = used_module_slots(project);
    std::vector<std::size_t> added;
    for (std::size_t slot = 1; added.size() < clip.modules.size(); ++slot) {
        if (slot + 1 >= EditLimits::slots) { // Events store the number plus one.
            return {};
        }
        if (slot >= used.size() || !used[slot]) {
            added.push_back(slot);
        }
    }
    if (added.empty()) {
        return added;
    }
    project.modules.resize(std::max(project.modules.size(), added.back() + 1));
    std::vector<Module*> objects;
    for (std::size_t i = 0; i < added.size(); ++i) {
        auto& module = project.modules[added[i]].emplace(clip.modules[i]);
        for (auto& input : module.inputs) {
            if (input != Module::no_link) {
                input = static_cast<std::int32_t>(added.at(static_cast<std::size_t>(input)));
            }
        }
        objects.push_back(&module);
    }
    move_all(objects, x, y);
    return added;
}

std::vector<std::size_t> duplicate_modules(Project& project, std::span<const std::size_t> slots,
                                           std::int32_t x, std::int32_t y) {
    auto modules = chosen_modules(project, slots);
    std::erase(modules, std::size_t{0});
    const auto links = output_links(project);
    const auto added = paste_modules(project, copy_modules(project, modules), x, y);
    if (added.empty()) {
        return added;
    }
    std::optional<std::uint32_t> fixed;
    for (const auto& link : links) { // Sorted by where they come from.
        const auto from = place_in(modules, link.from);
        const auto to = place_in(modules, link.to);
        if (from && !to) {
            write_link(*project.modules[link.to], added[*from],
                       static_cast<std::int32_t>(link.port), link.target);
        } else if (to && !from) {
            if (fixed != link.from) {
                fixed = link.from;
                fix_ports(project, link.from);
            }
            write_link(*project.modules[added[*to]], link.from, max_port + 1, link.target,
                       link.input);
            fix_ports(project, link.from);
        }
    }
    return added;
}

} // namespace tracker::core
