#include "core/history.h"

#include <algorithm>
#include <utility>

namespace tracker::core {

namespace {

/// A copy without patterns and modules. A field that is missing here can't be undone;
/// history_test.cpp checks them all.
Project header_of(const Project& project) {
    Project header;
    header.name = project.name;
    header.version = project.version;
    header.base_version = project.base_version;
    header.flags = project.flags;
    header.bpm = project.bpm;
    header.ticks_per_line = project.ticks_per_line;
    header.whole_tick_delays = project.whole_tick_delays;
    header.restart_line = project.restart_line;
    header.global_volume = project.global_volume;
    header.grid_beat = project.grid_beat;
    header.grid_bar = project.grid_bar;
    header.sync = project.sync;
    header.foreign = project.foreign;
    header.foreign_members = project.foreign_members;
    header.foreign_files = project.foreign_files;
    return header;
}

std::size_t size_of(const PatternSlot& slot) {
    const auto* pattern = std::get_if<Pattern>(&slot.content);
    return sizeof(slot) + (pattern ? pattern->events.size() * sizeof(NoteEvent) : 0);
}

std::size_t size_of(const std::optional<Module>& module) {
    std::size_t size = sizeof(module);
    if (module) {
        for (const auto& data : module->data) {
            size += data.bytes.size();
        }
    }
    return size;
}

template <typename T> T slot_or_empty(const std::vector<T>& slots, std::size_t i) {
    return i < slots.size() ? slots[i] : T{};
}

/// Copies a module, but not its data.
std::optional<Module> without_data(const std::optional<Module>& source) {
    Module copy;
    copy.name = source->name;
    copy.type = source->type;
    copy.flags = source->flags;
    copy.finetune = source->finetune;
    copy.relative_note = source->relative_note;
    copy.x = source->x;
    copy.y = source->y;
    copy.layer = source->layer;
    copy.scale = source->scale;
    copy.color = source->color;
    copy.picture = source->picture;
    copy.inputs = source->inputs;
    copy.input_ports = source->input_ports;
    copy.input_targets = source->input_targets;
    copy.controllers = source->controllers;
    copy.midi_controls = source->midi_controls;
    copy.midi_notes = source->midi_notes;
    copy.midi_output = source->midi_output;
    copy.data_slots = source->data_slots;
    copy.foreign = source->foreign;
    copy.foreign_members = source->foreign_members;
    return copy;
}

} // namespace

bool History::Step::empty() const noexcept {
    return !header && patterns.empty() && modules.empty() && patterns_before == patterns_after &&
           modules_before == modules_after;
}

History::History(Project project, Limits limits)
    : limits_(limits), project_(std::make_shared<const Project>(std::move(project))) {}

History::Step History::compare(const Project& before, const Project& after) {
    Step step;
    auto old_header = header_of(before);
    auto new_header = header_of(after);
    if (old_header != new_header) {
        step.header = Change<Project>{0, std::move(old_header), std::move(new_header)};
    }
    step.patterns_before = before.patterns.size();
    step.patterns_after = after.patterns.size();
    for (std::size_t i = 0; i < std::max(before.patterns.size(), after.patterns.size()); ++i) {
        if (i < before.patterns.size() && i < after.patterns.size() &&
            before.patterns[i] == after.patterns[i]) {
            continue;
        }
        step.patterns.push_back(
            {i, slot_or_empty(before.patterns, i), slot_or_empty(after.patterns, i)});
        const auto& change = step.patterns.back();
        step.bytes += size_of(change.before) + size_of(change.after);
    }
    step.modules_before = before.modules.size();
    step.modules_after = after.modules.size();
    for (std::size_t i = 0; i < std::max(before.modules.size(), after.modules.size()); ++i) {
        const bool in_both = i < before.modules.size() && i < after.modules.size();
        if (in_both && before.modules[i] == after.modules[i]) {
            continue;
        }
        ModuleChange change;
        change.slot = i;
        change.same_data = in_both && before.modules[i] && after.modules[i] &&
                           before.modules[i]->data == after.modules[i]->data;
        if (change.same_data) {
            change.before = without_data(before.modules[i]);
            change.after = without_data(after.modules[i]);
        } else {
            change.before = slot_or_empty(before.modules, i);
            change.after = slot_or_empty(after.modules, i);
        }
        step.bytes += size_of(change.before) + size_of(change.after);
        step.modules.push_back(std::move(change));
    }
    return step;
}

bool History::commit(Project next, std::string name, std::string_view merge) {
    const bool merging = !merge.empty() && merge == merge_ && merge_base_ != nullptr;
    if (merging && *project_ == next) {
        return false;
    }
    const auto base = merging ? merge_base_ : project_;
    auto step = compare(*base, next);
    if (!merging && step.empty()) {
        return false;
    }
    step.name = std::move(name);
    if (merging) {
        step.version_before = steps_[done_ - 1].version_before;
        steps_.resize(done_ - 1);
    } else {
        step.version_before = version_;
        steps_.resize(done_);
    }
    project_ = std::make_shared<const Project>(std::move(next));
    if (step.empty()) { // The merged edits have cancelled each other out.
        version_ = step.version_before;
        done_ = steps_.size();
        end_merge();
        return true;
    }
    version_ = step.version_after = ++last_version_;
    steps_.push_back(std::move(step));
    done_ = steps_.size();
    merge_ = merge;
    merge_base_ = merge.empty() ? nullptr : base;
    trim();
    return true;
}

void History::end_merge() noexcept {
    merge_.clear();
    merge_base_.reset();
}

void History::trim() {
    std::size_t bytes = 0;
    std::size_t kept = 0;
    while (kept < steps_.size() && kept < limits_.steps) {
        bytes += steps_[steps_.size() - 1 - kept].bytes;
        if (bytes > limits_.bytes && kept > 0) {
            break;
        }
        ++kept;
    }
    steps_.erase(steps_.begin(), steps_.end() - static_cast<std::ptrdiff_t>(kept));
    done_ = steps_.size();
}

void History::apply(const Step& step, bool forward) {
    auto project = *project_;
    if (step.header) {
        auto header = forward ? step.header->after : step.header->before;
        header.patterns = std::move(project.patterns);
        header.modules = std::move(project.modules);
        project = std::move(header);
    }
    const auto patterns = forward ? step.patterns_after : step.patterns_before;
    const auto modules = forward ? step.modules_after : step.modules_before;
    project.patterns.resize(patterns);
    project.modules.resize(modules);
    for (const auto& change : step.patterns) {
        if (change.slot < patterns) {
            project.patterns[change.slot] = forward ? change.after : change.before;
        }
    }
    for (const auto& change : step.modules) {
        if (change.slot >= modules) {
            continue;
        }
        auto module = forward ? change.after : change.before;
        if (change.same_data) {
            module->data = std::move(project.modules[change.slot]->data);
        }
        project.modules[change.slot] = std::move(module);
    }
    project_ = std::make_shared<const Project>(std::move(project));
    version_ = forward ? step.version_after : step.version_before;
    end_merge();
}

bool History::undo() {
    if (done_ == 0) {
        return false;
    }
    apply(steps_[--done_], false);
    return true;
}

bool History::redo() {
    if (done_ == steps_.size()) {
        return false;
    }
    apply(steps_[done_++], true);
    return true;
}

const std::string* History::undo_name() const noexcept {
    return done_ > 0 ? &steps_[done_ - 1].name : nullptr;
}

const std::string* History::redo_name() const noexcept {
    return done_ < steps_.size() ? &steps_[done_].name : nullptr;
}

} // namespace tracker::core
