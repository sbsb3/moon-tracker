#include "app/session.h"

#include "editor/instrument.h"
#include "editor/module_tools.h"
#include "editor/module_types.h"
#include "editor/recording.h"
#include "formats/import_result.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <memory>
#include <random>
#include <utility>

namespace tracker::app {

namespace {

constexpr std::uint8_t record_controller = 8; ///< Of a Sampler, as in patterns.

} // namespace

bool SlotSelection::contains(std::size_t slot) const {
    return std::ranges::binary_search(slots_, slot);
}

std::size_t SlotSelection::set(std::vector<std::size_t> slots, std::size_t wanted) {
    slots_ = std::move(slots);
    std::ranges::sort(slots_);
    slots_.erase(std::ranges::unique(slots_).begin(), slots_.end());
    return slots_.empty() || contains(wanted) ? wanted : slots_.front();
}

std::size_t SlotSelection::toggle(std::size_t slot, std::size_t current) {
    auto slots = slots_;
    if (!contains(slot)) {
        slots.push_back(slot);
        current = slot;
    } else if (slots.size() > 1) {
        std::erase(slots, slot);
    }
    return set(std::move(slots), current);
}

Session::Session(Platform& platform, SoundSettings sound)
    : random_seed(std::random_device{}()), platform_(platform), sound_(std::move(sound)) {
    song_replaced();
}

Session::~Session() { platform_.stop_sound(); }

void Session::start_player() {
    platform_.stop_sound(); // Its threads use the old player.
    forget_notes();
    brush.forget_held();
    midi_values_.clear();
    recording_.reset();
    sound_takes_.clear();
    metronome_ = {.beat = 0, .bar = 0};
    player_ = std::make_unique<engine::Player>(
        current(), engine::EngineConfig{.sample_rate = sound_.sample_rate});
    status_ = player_->status();
    load_ = {};
    level_ = {};
    module_levels_.clear();
    engine::MidiMessage stale;
    while (midi_.pop(stale)) {
    }
    send_midi_map();
    repeats_ = false;
    choose_devices();
    start_sound();
}

void Session::start_sound() {
    listening_ = wants_to_listen();
    auto settings = sound_;
    settings.listen = listening_;
    platform_.start_sound(*player_, midi_, settings);
}

void Session::choose_devices() {
    auto ports = editor::midi_ports(project());
    if (ports != played_ports_) {
        played_ports_ = std::move(ports);
        platform_.play_devices(played_ports_);
    }
}

void Session::find_midi_outputs() {
    midi_outputs.clear();
    for (auto& port : platform_.midi_outputs()) { // Devices with the same name are used alike.
        if (std::ranges::find(midi_outputs, port) == midi_outputs.end()) {
            midi_outputs.push_back(std::move(port));
        }
    }
}

bool Session::wants_to_listen() const {
    return sound_.listen && std::ranges::any_of(project().modules, [](const auto& entry) {
               return entry && entry->type == editor::input_type;
           });
}

void Session::song_replaced() {
    inside_.clear();
    outer_views_.clear();
    open_request_.reset();
    close_request_ = false;
    show_song(first_view());
}

Session::View Session::first_view() const {
    View view;
    for (std::size_t i = 1; i < project().modules.size() && view.module == 0; ++i) {
        view.module = project().modules[i] ? i : 0;
    }
    for (std::size_t i = 0; i < project().patterns.size(); ++i) {
        if (project().pattern_for_slot(i) != nullptr) {
            view.pattern_slot = i;
            break;
        }
    }
    return view;
}

void Session::show_song(const View& view) {
    ++songs;
    module = view.module;
    pattern_slot = view.pattern_slot;
    cursor = view.cursor;
    timeline_cursor = view.timeline_cursor;
    selection.reset();
    modules_ = {};
    patterns_ = {};
    fix_selection();
    start_player();
}

void Session::follow_requests() {
    const auto slot = std::exchange(open_request_, std::nullopt);
    const bool close = std::exchange(close_request_, false);
    if (close && !inside_.empty()) {
        settle();
        document_.history().end_merge(); // The same key means something else in another song.
        inside_.close();
        const auto view = outer_views_.back();
        outer_views_.pop_back();
        show_song(view);
    } else if (slot) {
        settle();
        document_.history().end_merge();
        if (auto error = inside_.open(project(), *slot); !error.empty()) {
            message = std::move(error);
            return;
        }
        outer_views_.push_back({*slot, pattern_slot, cursor, timeline_cursor});
        show_song(first_view());
    }
}

std::string Session::place() const {
    std::string names;
    for (std::size_t level = 0; level < inside_.depth(); ++level) {
        const auto& around = level == 0 ? document_.project() : *inside_.song(level - 1);
        const auto slot = inside_.slot(level);
        names += std::format("{}{:02X} {}", level == 0 ? "" : " > ", slot,
                             formats::printable(around.modules[slot]->name));
    }
    return names;
}

bool Session::commit(core::Project next, std::string name, std::string_view merge) {
    if (inside_.empty()) {
        return document_.history().commit(std::move(next), std::move(name), merge);
    }
    if (next == project()) {
        return false;
    }
    auto outermost = document_.project();
    if (auto error = inside_.store(outermost, std::move(next)); !error.empty()) {
        message = std::move(error);
        return false;
    }
    return document_.history().commit(std::move(outermost), std::move(name), merge);
}

void Session::set_sound(const SoundSettings& settings) {
    if (settings.sample_rate != sound_.sample_rate) {
        settle();
        sound_ = settings;
        start_player();
    } else if (settings != sound_) {
        platform_.stop_sound();
        if (settings.midi != sound_.midi) {
            // The ends of the notes that are held may never come, or for other keys.
            player_->silence();
            brush.forget_held();
        }
        sound_ = settings;
        send_midi_map();
        start_sound();
    }
}

void Session::update() {
    earlier_.clear();
    follow_requests();
    used_key = ImGuiKey_None;
    if (!auditioned_.empty() && !auditioning() && ImGui::GetTime() >= audition_end_) {
        end_audition();
    }
    if (wants_to_listen() != listening_) {
        platform_.stop_sound();
        start_sound();
    }
    player_->poll();
    status_ = player_->status();
    if (timeline_look.repeat != repeats_ && player_->set_loop(timeline_look.repeat)) {
        repeats_ = timeline_look.repeat;
    }
    if (status_.playing && status_.pattern && next_pattern_ != pattern_slot &&
        pattern() != nullptr && player_->set_next_pattern(pattern_slot)) {
        next_pattern_ = pattern_slot;
    }
    const auto peaks = player_->take_peaks();
    const float fall = std::exp2(-ImGui::GetIO().DeltaTime * 6.0F); // 36 dB per second.
    level_ = {.left = std::max(peaks.left, level_.left * fall),
              .right = std::max(peaks.right, level_.right * fall)};
    const bool watched = std::exchange(watch_modules, false);
    player_->watch_modules(watched);
    module_levels_.resize(watched ? project().modules.size() : 0);
    for (std::size_t i = 0; i < module_levels_.size(); ++i) {
        module_levels_[i] = std::max(player_->take_module_peak(i), module_levels_[i] * fall);
    }
    sound_status_ = platform_.poll_sound();
    read_midi();
    read_performance();
    read_sound_takes();
    update_metronome();
    if (ImGui::GetTime() >= next_load_) {
        next_load_ = ImGui::GetTime() + 0.5;
        load_ = player_->load();
    }
}

void Session::changed() {
    fix_selection();
    player_->set_project(current());
    send_midi_map();
    choose_devices();
}

void Session::undo() {
    settle(); // Then it is what gets undone.
    const auto* const latest = document_.history().undo_name();
    const auto name = latest != nullptr ? *latest : std::string();
    keep_version();
    if (document_.history().undo()) {
        history_moved(name);
    }
}

void Session::redo() {
    settle();
    const auto* const latest = document_.history().redo_name();
    const auto name = latest != nullptr ? *latest : std::string();
    keep_version();
    if (document_.history().redo()) {
        history_moved(name);
    }
}

void Session::history_moved(const std::string& name) {
    if (inside_.empty()) {
        changed();
        return;
    }
    const auto before = current();
    const auto depth = inside_.depth();
    inside_.reload(document_.project());
    if (inside_.depth() != depth) { // The module that this song was in is gone.
        const auto view = outer_views_[inside_.depth()];
        outer_views_.resize(inside_.depth());
        show_song(view);
        message = "This is the song around the one that was shown";
        return;
    }
    if (project() == *before) { // Nothing here shows what has happened.
        message = std::format("In another song: {}", name);
    }
    changed();
}

void Session::play(std::int64_t line) {
    finish_recording();
    forget_notes();
    player_->play(line);
}

void Session::play_pattern() {
    if (pattern() != nullptr) {
        finish_recording();
        forget_notes();
        player_->play_pattern(pattern_slot);
        next_pattern_ = pattern_slot;
    }
}

void Session::seek(std::int64_t line) {
    timeline_cursor =
        static_cast<std::int32_t>(std::clamp<std::int64_t>(line, 0, core::EditLimits::position));
    if (status_.playing && !status_.pattern) {
        play(timeline_cursor);
    }
}

void Session::stop() {
    finish_recording();
    // A second stop ends what still sounds, such as a long echo.
    if (status_.playing) {
        player_->stop();
    } else {
        player_->silence();
        forget_notes();
        brush.forget_held();
    }
}

void Session::toggle_recording() {
    if (recording_) {
        finish_recording();
        return;
    }
    if (++take_ == 0) {
        ++take_; // 0 means none.
    }
    static_cast<void>(player_->take_lost());
    if (!player_->record(take_)) {
        message = "Nothing can be recorded without sound";
        return;
    }
    // A pattern that repeats has no place in the song for what comes after it.
    if (!status_.playing || status_.pattern) {
        forget_notes();
        player_->play(status_.playing ? status_.line : timeline_cursor);
    }
    recording_.emplace();
}

void Session::finish_recording() {
    if (!recording_) {
        return;
    }
    read_performance();
    if (!recording_) {
        return; // It was too long and has just ended.
    }
    const auto take = *std::exchange(recording_, std::nullopt);
    player_->record(0);
    editor::Recorded recorded;
    edit("Record", [&](core::Project& next) {
        const auto* const current = pattern();
        recorded =
            editor::add_recording(next, take.events, take.end, status_.ticks_per_line,
                                  current != nullptr ? project().patterns[pattern_slot].y : 0,
                                  record.options, random_seed++);
        return recorded.slot.has_value();
    });
    if (recorded.slot) {
        select_pattern(*recorded.slot);
        message = std::format("Recorded {} notes and {} changes of controllers", recorded.notes,
                              recorded.changes);
    } else {
        message = "Nothing was recorded";
    }
    if (const auto missing = recorded.left_out + take.lost; missing > 0) {
        message += std::format(". {} more had no room", missing);
    }
}

void Session::read_performance() {
    constexpr std::int64_t longest = 16384; // Lines.
    constexpr std::size_t most = 1U << 18U; // Events.
    engine::Performed performed;
    if (recording_ && !recording_->events.empty()) {
        // The status is from after these events.
        recording_->end = std::max(recording_->end, status_.line + 1);
    }
    while (player_->next_performed(performed)) {
        if (recording_ && performed.take == take_) {
            recording_->events.push_back(performed);
            recording_->end = std::max(recording_->end, performed.position.line + 1);
        }
    }
    if (!recording_) {
        return;
    }
    recording_->lost += player_->take_lost();
    if (!recording_->events.empty() &&
        (recording_->events.size() >= most ||
         recording_->end - recording_->events.front().position.line >= longest)) {
        finish_recording();
        message += ". A recording can't be longer";
    }
}

const Session::SoundTake* Session::sound_take(std::size_t slot) const noexcept {
    const auto take = std::ranges::find(sound_takes_, slot, &SoundTake::module);
    return take == sound_takes_.end() ? nullptr : &*take;
}

void Session::toggle_sound_recording() {
    const auto* const sampler = selected_module();
    if (sampler == nullptr || sampler->type != editor::sampler_type) {
        return;
    }
    const bool begins = sound_take(module) == nullptr;
    if (begins && std::ranges::none_of(sampler->inputs, [&](std::int32_t input) {
            return project().has_module(input);
        })) {
        message = "Connect another module to the Sampler, which records what it gets from there";
        return;
    }
    if (!player_->automate(static_cast<std::uint32_t>(module), record_controller,
                           begins ? modules::Sampler::running : modules::Sampler::stopped)) {
        message = "Nothing can be recorded without sound";
    }
}

void Session::read_sound_takes() {
    constexpr std::size_t most = std::size_t{1} << 25U; // Values: almost six minutes in stereo.
    using Type = engine::SoundRecorder::Piece::Type;
    engine::SoundRecorder::Piece piece;
    std::vector<float> values;
    while (player_->next_sound(piece, values)) {
        if (piece.type == Type::begin) {
            sound_takes_.push_back({piece.take, piece.module, piece.format, {}});
            continue;
        }
        const auto take = std::ranges::find(sound_takes_, piece.take, &SoundTake::number);
        if (take == sound_takes_.end()) {
            continue; // It was ended here.
        }
        take->values.insert(take->values.end(), values.begin(), values.end());
        const bool full = take->values.size() >= most;
        if (full) {
            player_->automate(static_cast<std::uint32_t>(take->module), record_controller,
                              modules::Sampler::stopped);
        }
        if (full || piece.type == Type::end) {
            auto finished = std::move(*take);
            sound_takes_.erase(take);
            store_sound_take(std::move(finished));
            message += full ? ". A recording can't be longer" : "";
        }
    }
    if (const auto lost = player_->take_lost_sound(); lost > 0) {
        message = std::format("{} frames of a recording were lost", lost);
    }
}

void Session::store_sound_take(SoundTake take) {
    if (take.values.empty()) {
        message = "Nothing was recorded, because no sound was loud enough";
        return;
    }
    const auto seconds = take.seconds();
    const bool stored = edit("Record a sample", [&](core::Project& next) {
        return next.has_module(static_cast<std::int64_t>(take.module)) &&
               next.modules[take.module]->type == editor::sampler_type &&
               editor::store_recording(*next.modules[take.module], take.format,
                                       std::move(take.values));
    });
    if (stored) {
        message = std::format("Recorded {:.1f} seconds into module {:02X}", seconds, take.module);
    }
}

void Session::finish_sound_takes() {
    read_sound_takes();
    for (auto& take : std::exchange(sound_takes_, {})) {
        player_->automate(static_cast<std::uint32_t>(take.module), record_controller,
                          modules::Sampler::stopped);
        store_sound_take(std::move(take));
    }
}

void Session::record_change(const modules::ControllerInfo& info, std::int32_t value) {
    if (recording_ && info.sunvox_number != 0) {
        player_->automate(static_cast<std::uint32_t>(module), info.sunvox_number,
                          editor::pattern_value(info, value));
    }
}

void Session::update_metronome() {
    auto wanted = editor::TimeGrid{.beat = 0, .bar = 0};
    if (recording_ && record.metronome) {
        wanted = editor::grid_of(project());
    }
    if (wanted != metronome_ && player_->set_metronome(wanted.beat, wanted.bar)) {
        metronome_ = wanted;
    }
}

void Session::press(std::uint8_t note) {
    if (note == 0 || note > core::highest_note ||
        std::ranges::find(held_, note, &HeldNote::note) != held_.end() || module == 0) {
        return;
    }
    const auto slot = static_cast<std::uint32_t>(module);
    held_.push_back(
        {note, slot,
         player_->note_on(slot, static_cast<std::uint8_t>(note - 1), modules::max_velocity)});
    brush.press({.note = note, .module = static_cast<std::uint16_t>(module + 1)});
}

void Session::release(std::uint8_t note) {
    brush.release(note);
    const auto found = std::ranges::find(held_, note, &HeldNote::note);
    if (found != held_.end()) {
        player_->note_off(found->module, found->id);
        held_.erase(found);
    }
}

bool Session::sounds(std::uint8_t note) const noexcept {
    return std::ranges::find(held_, note, &HeldNote::note) != held_.end() ||
           std::ranges::find(auditioned_, note, &HeldNote::note) != auditioned_.end();
}

void Session::forget_notes() {
    held_.clear();
    auditioned_.clear();
    touch_.reset();
}

void Session::audition(std::span<const core::NoteEvent> cells) {
    constexpr double least = 0.3; // Seconds. A menu is clicked by releasing the button.
    end_audition();
    for (const auto& note : editor::audible_notes(cells, module)) {
        if (note.module != 0 && project().has_module(note.module)) {
            auditioned_.push_back(
                {static_cast<std::uint8_t>(note.key + 1), note.module,
                 player_->note_on(note.module, note.key, note.velocity, note.bend)});
        }
    }
    audition_end_ = ImGui::GetTime() + least;
    audition_keys_.clear();
    for (int i = ImGuiKey_NamedKey_BEGIN; i < ImGuiKey_NamedKey_END; ++i) {
        const auto key = static_cast<ImGuiKey>(i);
        const bool modifier = i >= ImGuiKey_LeftCtrl && i <= ImGuiKey_RightSuper;
        const bool mouse = i == ImGuiKey_MouseLeft && ImGui::IsKeyDown(key);
        if (!modifier && i < ImGuiKey_ReservedForModCtrl && (mouse || ImGui::IsKeyPressed(key))) {
            audition_keys_.push_back(key);
        }
    }
}

bool Session::auditioning() const {
    return !auditioned_.empty() &&
           std::ranges::any_of(audition_keys_, [](ImGuiKey key) { return ImGui::IsKeyDown(key); });
}

void Session::end_audition() {
    for (const auto& note : std::exchange(auditioned_, {})) {
        player_->note_off(note.module, note.id);
    }
}

bool Session::copy_to_brush(const core::Block& block, core::Columns columns, bool play) {
    if (pattern() == nullptr) {
        return false;
    }
    if (!brush.set(core::copy_block(*pattern(), block, columns))) {
        return false;
    }
    if (play) {
        play_brush();
    }
    return true;
}

void Session::play_brush() {
    if (!brush.empty()) {
        audition(std::span(brush.clip().events).first(brush.clip().tracks));
    }
}

void Session::touch(std::int32_t pitch, std::int32_t velocity) {
    if (touch_) {
        const auto key = static_cast<std::uint8_t>(touch_->note - 1);
        player_->bend_note(touch_->module, key, pitch - key * 256, touch_->id);
        player_->change_velocity(touch_->module, velocity, touch_->id);
    } else if (module != 0) {
        const auto slot = static_cast<std::uint32_t>(module);
        const auto note = editor::note_at(pitch);
        touch_ = HeldNote{static_cast<std::uint8_t>(note.key + 1), slot,
                          player_->note_on(slot, note.key, velocity, note.bend)};
    }
}

void Session::end_touch() {
    if (touch_) {
        player_->note_off(touch_->module, touch_->id);
        touch_.reset();
    }
}

bool Session::can_write() const { return writing && !recording_ && pattern() != nullptr; }

template <typename Change> bool Session::write_cell(Change change) {
    if (!can_write()) {
        return false;
    }
    const auto live = follow ? playing_line() : std::nullopt;
    const auto line = write_line();
    bool possible = false;
    edit("Write a note", [&](core::Project& next) {
        auto* const event =
            core::cell(*core::pattern_for_slot(next, pattern_slot), cursor.track, line);
        possible = event != nullptr && change(*event);
        return possible;
    });
    if (possible && !live) {
        move_cursor(step);
    }
    return possible;
}

void Session::write_pitch(std::uint16_t pitch, std::uint8_t velocity) {
    const bool written = write_cell([&](core::NoteEvent& event) {
        if (event.controller != 0 || event.effect != 0 || module == 0) {
            return false;
        }
        event.note = core::NoteEvent::set_pitch;
        event.velocity = velocity;
        event.module = static_cast<std::uint16_t>(module + 1);
        event.value = pitch;
        return true;
    });
    if (!written && can_write()) {
        message = "The cell has a controller or an effect, which needs the place of the pitch";
    }
}

void Session::write_note(std::uint8_t note, std::uint8_t velocity,
                         std::optional<std::size_t> player) {
    const auto slot = player.value_or(module);
    write_cell([&](core::NoteEvent& event) {
        if (note == core::NoteEvent::set_pitch && event.controller == 0 && event.effect == 0 &&
            event.value == 0) {
            // Begin with the pitch of the note that was there, or of the keyboard's first key.
            const bool named = event.note != 0 && event.note <= core::highest_note;
            event.value =
                core::pitch_value(named ? event.note : static_cast<std::uint8_t>(octave * 12 + 1));
        }
        event.note = note;
        event.velocity = velocity != 0 ? velocity : event.velocity;
        if (note != core::NoteEvent::note_off && note != core::NoteEvent::previous_track &&
            slot != 0) {
            event.module = static_cast<std::uint16_t>(slot + 1);
        }
        return true;
    });
}

void Session::move_cursor(std::int64_t lines) {
    if (const auto* current = pattern(); current != nullptr && current->lines > 0) {
        cursor.line = static_cast<std::uint32_t>(
            std::clamp<std::int64_t>(cursor.line + lines, 0, current->lines - 1));
    }
}

const core::Pattern* Session::pattern() const { return project().pattern_for_slot(pattern_slot); }

std::optional<std::uint32_t> Session::playing_line() const {
    const auto* current = pattern();
    if (!status_.playing || current == nullptr ||
        (status_.pattern && *status_.pattern != pattern_slot)) {
        return std::nullopt;
    }
    const auto line = status_.line - project().patterns[pattern_slot].x;
    return line >= 0 && line < current->lines ? std::optional(static_cast<std::uint32_t>(line))
                                              : std::nullopt;
}

std::uint32_t Session::write_line() const {
    return (follow ? playing_line() : std::nullopt).value_or(cursor.line);
}

std::int64_t Session::cursor_song_line() const {
    return pattern() == nullptr
               ? 0
               : std::max<std::int64_t>(
                     std::int64_t{project().patterns[pattern_slot].x} + cursor.line, 0);
}

core::Block Session::block() const {
    return selection.value_or(core::Block{cursor.track, cursor.line, 1, 1});
}

const core::Module* Session::selected_module() const {
    return project().has_module(static_cast<std::int64_t>(module)) ? &*project().modules[module]
                                                                   : nullptr;
}

void Session::set_module(std::size_t slot) {
    if (slot != module) {
        module = slot;
        send_midi_map();
    }
}

void Session::set_pattern(std::size_t slot) {
    if (slot != pattern_slot) {
        pattern_slot = slot;
        selection.reset();
        fix_selection();
    }
}

void Session::select_module(std::size_t slot) { select_modules({slot}); }
void Session::select_pattern(std::size_t slot) { select_patterns({slot}); }

void Session::select_modules(std::vector<std::size_t> slots, std::optional<std::size_t> current) {
    set_module(modules_.set(std::move(slots), current.value_or(module)));
}

void Session::select_patterns(std::vector<std::size_t> slots, std::optional<std::size_t> current) {
    set_pattern(patterns_.set(std::move(slots), current.value_or(pattern_slot)));
}

void Session::toggle_module(std::size_t slot) { set_module(modules_.toggle(slot, module)); }
void Session::toggle_pattern(std::size_t slot) {
    set_pattern(patterns_.toggle(slot, pattern_slot));
}

void Session::fix_selection() {
    // What is left of the selection, or the current one alone.
    auto modules = modules_.slots();
    std::erase_if(modules, [&](std::size_t slot) {
        return !project().has_module(static_cast<std::int64_t>(slot));
    });
    if (modules.empty()) {
        module = selected_module() == nullptr ? 0 : module;
        if (selected_module() != nullptr) {
            modules = {module};
        }
    }
    module = modules_.set(std::move(modules), module);
    auto patterns = patterns_.slots();
    std::erase_if(patterns,
                  [&](std::size_t slot) { return project().pattern_for_slot(slot) == nullptr; });
    if (patterns.empty() && pattern() != nullptr) {
        patterns = {pattern_slot};
    }
    if (const auto slot = patterns_.set(std::move(patterns), pattern_slot); slot != pattern_slot) {
        pattern_slot = slot;
        selection.reset();
    }
    const auto* current = pattern();
    if (current == nullptr) {
        selection.reset();
        cursor = {};
        return;
    }
    cursor.line = std::min(cursor.line, std::max(current->lines, 1U) - 1);
    cursor.track = std::min(cursor.track, std::max(current->tracks, 1U) - 1);
    if (selection && (selection->track + selection->tracks > current->tracks ||
                      selection->line + selection->lines > current->lines)) {
        selection.reset();
    }
}

void Session::send_midi_map() {
    midi_map_ = editor::midi_map(project(), module, sound_.midi.note_channel);
    player_->set_midi_map(midi_map_);
}

std::optional<std::size_t> Session::midi_module(std::size_t channel) const {
    const auto& layers = midi_map_.note_modules.at(channel);
    if (std::ranges::find(layers, module) != layers.end() && module != 0) {
        return module;
    }
    return layers[0] != engine::MidiMap::no_module ? std::optional<std::size_t>(layers[0])
                                                   : std::nullopt;
}

void Session::read_midi() {
    constexpr unsigned note_off = 0x80;
    constexpr unsigned note_on = 0x90;
    constexpr unsigned control_change = 0xB0;
    constexpr double rest = 0.25; // Seconds.
    engine::MidiMessage midi_message;
    while (midi_.pop(midi_message)) {
        const auto [status, first, second] = midi_message.bytes;
        const auto kind = status & 0xF0U;
        if (engine::MidiSync::concerns(midi_message)) {
            read_midi_transport(status);
            continue;
        }
        // The player has made the sound already.
        if (midi_message.size == 3 && (kind == note_on || kind == note_off) &&
            first < core::highest_note) {
            const auto note = static_cast<std::uint8_t>(first + 1);
            if (kind == note_off || second == 0) {
                brush.release(note);
                continue;
            }
            const auto played = midi_module(status & 0x0FU);
            if (!played) {
                continue; // What nobody hears isn't written either.
            }
            const auto velocity = editor::pattern_velocity(second * modules::max_velocity / 0x7F);
            brush.press({.note = note,
                         .velocity = velocity,
                         .module = static_cast<std::uint16_t>(*played + 1)});
            if (focused == Panel::pattern) {
                write_note(note, velocity, played);
            }
        } else if (midi_message.size == 3 && (midi_message.bytes[0] & 0xF0U) == control_change &&
                   midi_message.bytes[1] <= core::MidiControl::highest_number &&
                   midi_message.bytes[2] < 0x80) {
            read_midi_control(midi_message);
        }
    }
    if (!midi_values_.empty() && ImGui::GetTime() - midi_time_ >= rest) {
        store_midi();
    }
}

void Session::read_midi_transport(std::uint8_t status) {
    constexpr std::uint8_t start = 0xFA;
    constexpr std::uint8_t resume = 0xFB;
    constexpr std::uint8_t stop = 0xFC;
    if (!midi_map_.sync.transport) {
        return;
    }
    if (status == stop) {
        finish_recording();
    } else if ((status == start || status == resume) && !recording_) {
        forget_notes(); // The player has cut them.
        brush.forget_held();
    }
}

void Session::read_midi_control(const engine::MidiMessage& received) {
    const auto channel = static_cast<std::uint8_t>(received.bytes[0] & 0x0FU);
    const auto number = received.bytes[1];
    heard_control = {static_cast<std::uint8_t>(channel + 1), number};
    for (const auto& entry : midi_map_.controllers) {
        const auto value = entry.value_for(channel, number, received.bytes[2]);
        if (!value) {
            continue;
        }
        midi_time_ = ImGui::GetTime();
        const auto known = std::ranges::find_if(midi_values_, [&](const auto& other) {
            return other.module == entry.module && other.controller == entry.controller;
        });
        if (known == midi_values_.end()) {
            midi_values_.push_back({entry.module, entry.controller, *value});
        } else {
            known->value = *value;
        }
    }
}

std::optional<std::uint16_t> Session::midi_value(std::size_t slot, std::uint8_t controller) const {
    for (const auto& value : midi_values_) {
        if (value.module == slot && value.controller == controller) {
            return value.value;
        }
    }
    return std::nullopt;
}

void Session::store_midi() {
    const auto values = std::exchange(midi_values_, {});
    if (values.empty()) {
        return;
    }
    edit("Change controllers by MIDI", [&](core::Project& next) {
        for (const auto& [slot, controller, value] : values) {
            if (!next.has_module(static_cast<std::int64_t>(slot))) {
                continue;
            }
            auto& target = *next.modules[slot];
            const auto type = editor::module_type_of(target);
            if (!type) {
                continue;
            }
            const auto info = std::ranges::find(type->controllers, controller,
                                                &modules::ControllerInfo::sunvox_number);
            if (info != type->controllers.end() && editor::takes_midi(*info)) {
                editor::set_controller(target, *type, *info, info->from_automation(value));
            }
        }
    });
}

} // namespace tracker::app
