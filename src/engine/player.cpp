#include "engine/player.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace tracker::engine {

namespace {

constexpr double nanoseconds_per_second = 1.0e9;
constexpr auto relaxed = std::memory_order_relaxed;

EngineConfig with_metering(EngineConfig config) {
    config.metering = true;
    return config;
}

float share(std::uint64_t nanoseconds, std::uint64_t frames, std::uint32_t sample_rate) {
    return frames == 0 ? 0.0F
                       : static_cast<float>(static_cast<double>(nanoseconds) * sample_rate /
                                            (static_cast<double>(frames) * nanoseconds_per_second));
}

/// The control thread sets it back to 0. If that happens in between, a peak shows twice.
void raise_to_peak(std::atomic<float>& peak, std::span<const float> samples) noexcept {
    float highest = peak.load(relaxed);
    const float before = highest;
    for (const float sample : samples) {
        highest = std::max(highest, std::fabs(sample));
    }
    if (highest > before) {
        peak.store(highest, relaxed);
    }
}

} // namespace

Player::Player(std::shared_ptr<const core::Project> project, EngineConfig config)
    : engine_(std::move(project), with_metering(config)) {
    bpm_ = engine_.sequencer().bpm();
    ticks_per_line_ = engine_.sequencer().ticks_per_line();
    engine_.set_sound_recorder(&sound_recorder_);
    engine_.set_midi_sender(midi_sender_.get());
}

Player::~Player() {
    collect();
    Command command;
    while (commands_.pop(command)) {
        delete command.update;
        delete command.map;
    }
    delete map_;
}

void Player::set_project(std::shared_ptr<const core::Project> project) {
    waiting_project_ = std::move(project);
    poll();
}

void Player::set_midi_map(MidiMap map) {
    waiting_map_ = std::make_unique<const MidiMap>(std::move(map));
    poll();
}

void Player::poll() {
    collect();
    if (waiting_project_ && can_send_edit()) {
        auto update = engine_.prepare_update(std::move(waiting_project_));
        waiting_project_.reset();
        Command command;
        command.type = CommandType::update;
        command.update = update.get();
        // There is room, because only this thread adds commands.
        if (commands_.push(command)) {
            static_cast<void>(update.release());
            ++in_flight_;
        }
    }
    if (waiting_map_ && can_send_edit()) {
        Command command;
        command.type = CommandType::set_map;
        command.map = waiting_map_.get();
        if (commands_.push(command)) {
            static_cast<void>(waiting_map_.release());
            ++in_flight_;
        }
    }
}

bool Player::can_send_edit() const noexcept {
    return in_flight_ < max_in_flight && commands_.size() < max_commands;
}

void Player::collect() noexcept {
    Used used;
    while (used_.pop(used)) {
        delete used.update;
        delete used.map;
        --in_flight_;
    }
}

bool Player::settled() const noexcept {
    return in_flight_ == 0 && !waiting_project_ && !waiting_map_;
}

bool Player::play(std::int64_t line) noexcept {
    Command command;
    command.type = CommandType::play;
    command.value = line;
    return commands_.push(command);
}

bool Player::play_pattern(std::size_t slot) noexcept {
    Command command;
    command.type = CommandType::play_pattern;
    command.value = static_cast<std::int64_t>(slot);
    return commands_.push(command);
}

bool Player::set_next_pattern(std::size_t slot) noexcept {
    Command command;
    command.type = CommandType::set_next_pattern;
    command.value = static_cast<std::int64_t>(slot);
    return commands_.push(command);
}

bool Player::stop() noexcept {
    Command command;
    command.type = CommandType::stop;
    return commands_.push(command);
}

bool Player::silence() noexcept {
    Command command;
    command.type = CommandType::silence;
    return commands_.push(command);
}

bool Player::set_loop(bool loop) noexcept {
    Command command;
    command.type = CommandType::set_loop;
    command.value = loop ? 1 : 0;
    return commands_.push(command);
}

modules::NoteId Player::note_on(std::uint32_t module, std::uint8_t key, std::int32_t velocity,
                                std::int32_t bend) noexcept {
    if (key > 127) {
        return 0;
    }
    Command command;
    command.type = CommandType::note_on;
    command.number = key;
    command.module = module;
    command.bend = bend;
    command.value = velocity;
    command.note = Engine::live_note | control_note | ++last_note_;
    return commands_.push(command) ? command.note : 0;
}

bool Player::bend_note(std::uint32_t module, std::uint8_t key, std::int32_t bend,
                       modules::NoteId note) noexcept {
    Command command;
    command.type = CommandType::bend_note;
    command.number = key;
    command.module = module;
    command.bend = bend;
    command.note = note;
    return commands_.push(command);
}

bool Player::change_velocity(std::uint32_t module, std::int32_t velocity,
                             modules::NoteId note) noexcept {
    Command command;
    command.type = CommandType::change_velocity;
    command.module = module;
    command.value = velocity;
    command.note = note;
    return commands_.push(command);
}

bool Player::note_off(std::uint32_t module, modules::NoteId note) noexcept {
    Command command;
    command.type = CommandType::note_off;
    command.module = module;
    command.note = note;
    return commands_.push(command);
}

bool Player::automate(std::uint32_t module, std::uint8_t controller, std::uint16_t value) noexcept {
    Command command;
    command.type = CommandType::automate;
    command.number = controller;
    command.module = module;
    command.value = value;
    return commands_.push(command);
}

bool Player::record(std::uint32_t take) noexcept {
    Command command;
    command.type = CommandType::record;
    command.value = take;
    return commands_.push(command);
}

bool Player::set_metronome(std::uint32_t beat, std::uint32_t bar) noexcept {
    Command command;
    command.type = CommandType::set_metronome;
    command.module = beat;
    command.value = bar;
    return commands_.push(command);
}

Player::Status Player::status() const noexcept {
    const auto pattern = pattern_.load(relaxed);
    return {.playing = playing_.load(relaxed),
            .line = line_.load(relaxed),
            .bpm = bpm_.load(relaxed),
            .follows_clock = follows_clock_.load(relaxed),
            .ticks_per_line = ticks_per_line_.load(relaxed),
            .pattern =
                pattern < 0 ? std::nullopt : std::optional(static_cast<std::size_t>(pattern))};
}

Player::Load Player::load() {
    const auto rate = engine_.sample_rate();
    Load result;
    const auto busy = busy_.load(relaxed);
    const auto rendered = rendered_.load(relaxed);
    result.average = share(busy - load_busy_, rendered - load_rendered_, rate);
    result.peak = peak_.exchange(0.0F, relaxed);
    result.overruns = overruns_.load(relaxed);
    load_busy_ = busy;
    load_rendered_ = rendered;

    if (load_meters_ != engine_.meters()) {
        load_meters_ = engine_.meters();
        load_nanoseconds_.assign(load_meters_->nanoseconds.size(), 0);
        load_frames_ = 0;
    }
    const auto frames = load_meters_->frames.load(relaxed);
    for (std::size_t i = 0; i < load_nanoseconds_.size(); ++i) {
        const auto time = load_meters_->nanoseconds[i].load(relaxed);
        result.modules.push_back(share(time - load_nanoseconds_[i], frames - load_frames_, rate));
        load_nanoseconds_[i] = time;
    }
    load_frames_ = frames;
    return result;
}

Player::Peaks Player::take_peaks() noexcept {
    return {.left = left_peak_.exchange(0.0F, relaxed),
            .right = right_peak_.exchange(0.0F, relaxed)};
}

float Player::take_module_peak(std::size_t module) noexcept {
    return engine_.signals()->take_peak(module);
}

void Player::read_wave(std::size_t module, Signals::Wave& wave) const noexcept {
    engine_.signals()->read(module, wave);
}

void Player::read_sound(std::size_t module, Signals::Sound& sound) const noexcept {
    engine_.signals()->read(module, sound);
}

void Player::read_side(std::size_t module, Signals::Sound& side) const noexcept {
    engine_.signals()->read_side(module, side);
}

std::int64_t Player::now() noexcept {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

void Player::render(std::span<float> left, std::span<float> right, std::int64_t time) noexcept {
    const auto start = std::chrono::steady_clock::now();
    const auto frames = std::min(left.size(), right.size());
    midi_sender_->begin_block(time, static_cast<std::uint32_t>(frames), engine_.sample_rate());
    // Only what is there now, or a busy sender could keep this thread here.
    Command command;
    for (auto count = commands_.size(); count > 0 && commands_.pop(command); --count) {
        execute(command);
    }
    MidiMessage message;
    for (auto count = midi_.size(); count > 0 && midi_.pop(message); --count) {
        if (!MidiSync::concerns(message)) {
            midi_player_.handle(message, engine_);
        } else if (map_ != nullptr && midi_sync_.handle(message, map_->sync, recording_, engine_)) {
            midi_player_.forget();
        }
    }
    midi_sync_.update(time, map_ != nullptr ? map_->sync : MidiMap::Sync{}, engine_);
    engine_.watch(watching_.load(relaxed));
    Engine::Surroundings surroundings;
    if (frames > 0 && std::min(heard_left_.size(), heard_right_.size()) >= frames) {
        surroundings.outside = {heard_left_.data(), heard_right_.data()};
    }
    engine_.surround(surroundings, 0);
    engine_.render(left, right);
    engine_.surround({}, 0);
    hear({}, {});

    const auto& sequencer = engine_.sequencer();
    playing_.store(sequencer.playing(), relaxed);
    line_.store(std::max(sequencer.line(), sequencer.first_line()), relaxed);
    const auto alone = sequencer.pattern_alone();
    pattern_.store(alone ? static_cast<std::int64_t>(*alone) : -1, relaxed);
    const auto clock = midi_sync_.bpm();
    bpm_.store(clock.value_or(sequencer.bpm()), relaxed);
    follows_clock_.store(clock.has_value(), relaxed);
    ticks_per_line_.store(sequencer.ticks_per_line(), relaxed);

    if (frames == 0) {
        return;
    }
    raise_to_peak(left_peak_, left);
    raise_to_peak(right_peak_, right);
    const std::chrono::nanoseconds elapsed = std::chrono::steady_clock::now() - start;
    const auto spent = static_cast<std::uint64_t>(elapsed.count());
    busy_.fetch_add(spent, relaxed);
    rendered_.fetch_add(frames, relaxed);
    const float block_share = share(spent, frames, engine_.sample_rate());
    if (block_share > peak_.load(relaxed)) {
        peak_.store(block_share, relaxed);
    }
    if (block_share > 1.0F) {
        overruns_.fetch_add(1, relaxed);
    }
}

void Player::hear(std::span<const float> left, std::span<const float> right) noexcept {
    heard_left_ = left;
    heard_right_ = right;
}

void Player::execute(const Command& command) noexcept {
    switch (command.type) {
    case CommandType::play:
        engine_.start(command.value);
        midi_sync_.started_here();
        midi_player_.forget();
        break;
    case CommandType::play_pattern:
        engine_.start_pattern(static_cast<std::size_t>(command.value));
        midi_sync_.started_here();
        midi_player_.forget();
        break;
    case CommandType::set_next_pattern:
        engine_.set_next_pattern(static_cast<std::size_t>(command.value));
        break;
    case CommandType::stop:
        engine_.stop();
        break;
    case CommandType::silence:
        engine_.silence();
        midi_player_.forget();
        break;
    case CommandType::set_loop:
        engine_.set_loop(command.value != 0);
        break;
    case CommandType::note_on:
        engine_.note_on(command.module, command.number, static_cast<std::int32_t>(command.value),
                        command.bend, command.note);
        break;
    case CommandType::bend_note:
        engine_.bend_note(command.module, command.number, command.bend, command.note);
        break;
    case CommandType::change_velocity:
        engine_.change_velocity(command.module, static_cast<std::int32_t>(command.value),
                                command.note);
        break;
    case CommandType::note_off:
        engine_.note_off(command.module, command.note);
        break;
    case CommandType::automate:
        engine_.automate(command.module, command.number, static_cast<std::uint16_t>(command.value));
        break;
    case CommandType::record:
        performance_.begin(static_cast<std::uint32_t>(command.value));
        engine_.set_performance(command.value != 0 ? &performance_ : nullptr);
        engine_.sequencer().set_endless(command.value != 0);
        recording_ = command.value != 0;
        break;
    case CommandType::set_metronome:
        engine_.set_metronome(command.module, static_cast<std::uint32_t>(command.value));
        break;
    case CommandType::update:
        engine_.apply(*command.update);
        static_cast<void>(used_.push({command.update, nullptr})); // Never full.
        break;
    case CommandType::set_map:
        midi_player_.set_map(command.map);
        static_cast<void>(used_.push({nullptr, std::exchange(map_, command.map)}));
        break;
    }
}

} // namespace tracker::engine
