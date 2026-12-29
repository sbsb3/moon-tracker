// Tick timing, controller handling and mixing ported from the SunVox 1.3b engine,
// sunvox_engine.cpp and psynth/psynth_net.cpp.
// Copyright (C) 2002 - 2008 Alex Zolotov <nightradio@gmail.com>
// BSD-3-Clause; see THIRD_PARTY_NOTICES.md for the notice and PROVENANCE.md for the changes.

#include "engine/engine.h"

#include "engine/module_factory.h"
#include "modules/event_tools.h"
#include "modules/random.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <utility>

namespace tracker::engine {

namespace {

constexpr std::uint32_t frame = 256;             ///< Length of a frame in tick units.
constexpr std::uint32_t smoothing_divisor = 200; ///< 5 ms.
constexpr std::uint32_t max_global_volume = 1024;
constexpr float unity_volume = 256.0F;
constexpr std::int32_t unity_gain = 256;
/// 120 dB above full scale. Without a limit, a long chain of amplifying effects would overflow.
constexpr float max_level = 1048576.0F;

/// The generator from the C standard's example of rand(), which SunVox 1.3b uses too.
std::shared_ptr<const modules::NoiseTable> make_noise(std::uint32_t seed) {
    auto table = std::make_shared<modules::NoiseTable>();
    for (auto& value : *table) {
        seed = seed * 1103515245U + 12345U;
        value = static_cast<std::int8_t>(static_cast<std::uint8_t>(seed >> 16U));
    }
    return table;
}

/// The tempo that tick_length() turns into a length. Exact for all but extreme ones.
std::int32_t nearest_bpm(std::uint32_t sample_rate, std::uint32_t length) {
    constexpr std::uint64_t ticks = 60 * 256 / 24;
    const std::uint64_t divisor = std::max(length, 1U);
    return static_cast<std::int32_t>(
        std::max<std::uint64_t>((std::uint64_t{sample_rate} * ticks + divisor / 2) / divisor, 1));
}

} // namespace

class Engine::Output final : public modules::EventOutput {
public:
    Output(Engine& engine, std::size_t node, std::uint32_t frames) noexcept
        : engine_(&engine), node_(&engine.song_->nodes[node]),
          links_(engine.song_->plan.outputs(node)),
          note_ports_(engine.song_->plan.note_ports(node)),
          slot_(engine.song_->plan.nodes()[node].slot), frames_(frames) {}

    [[nodiscard]] std::size_t port_count() const noexcept override { return note_ports_.size(); }
    [[nodiscard]] std::uint32_t port(std::size_t index) const noexcept override {
        return note_ports_[index];
    }
    [[nodiscard]] bool has_controller(std::uint32_t port) const noexcept override {
        const auto link = std::ranges::lower_bound(links_, port, {}, &RenderPlan::Output::port);
        return link != links_.end() && link->port == port && link->controller != 0;
    }

    void send(std::uint32_t port, const modules::Event& event) noexcept override {
        using modules::EventType;
        // A muted module sends nothing, but may end what it began.
        if (node_->muted && event.type != EventType::note_off) {
            return;
        }
        for_each(port, [&](const RenderPlan::Output& link) {
            if (link.controller != 0) {
                return; // Only values travel there.
            }
            auto copy = event;
            copy.offset = std::min(copy.offset, frames_);
            if (copy.note != 0) {
                // The same note can reach a module in several ways.
                const auto path = std::uint64_t{slot_} << 32U | link.port;
                copy.note = modules::mix_bits(copy.note ^ modules::mix_bits(path)) | live_note;
            }
            if (copy.type == EventType::note_on || copy.type == EventType::pitch) {
                const auto to = engine_->song_->plan.nodes()[link.node].slot;
                copy.value = std::clamp(copy.value - engine_->song_->sequencer.tuning_of(to),
                                        -modules::pitch_base, modules::pitch_base);
            }
            if (leaves(link)) {
                copy.offset += engine_->offset_;
                engine_->surroundings_.events->send(all_ports, copy);
            } else {
                engine_->pass_on(link.node, copy);
            }
        });
    }

    void automate(std::uint32_t port, std::uint8_t controller, std::int32_t value,
                  std::uint32_t offset) noexcept override {
        if (node_->muted) {
            return;
        }
        for_each(port, [&](const RenderPlan::Output& link) {
            if (leaves(link)) {
                engine_->surroundings_.events->automate(
                    all_ports, number_for(link, controller), value,
                    engine_->offset_ + std::min(offset, frames_));
            } else {
                automate(link, number_for(link, controller), value, offset);
            }
        });
    }

    void set_hertz(std::uint32_t port, std::uint8_t controller, std::int32_t hertz,
                   std::int32_t lowest, std::int32_t highest,
                   std::uint32_t offset) noexcept override {
        if (node_->muted) {
            return;
        }
        for_each(port, [&](const RenderPlan::Output& link) {
            const auto number = number_for(link, controller);
            if (leaves(link)) {
                engine_->surroundings_.events->set_hertz(all_ports, number, hertz, lowest, highest,
                                                         engine_->offset_ +
                                                             std::min(offset, frames_));
                return;
            }
            const auto level = engine_->automation_for(link.node, number, hertz);
            automate(link, number, modules::between(lowest, highest, level), offset);
        });
    }

private:
    /// A link that leads to a controller has its number. Otherwise the module says which one.
    static std::uint8_t number_for(const RenderPlan::Output& link,
                                   std::uint8_t controller) noexcept {
        return link.controller != 0 ? link.controller : controller;
    }

    void automate(const RenderPlan::Output& link, std::uint8_t controller, std::int32_t value,
                  std::uint32_t offset) noexcept {
        if (auto event = engine_->controller_event(link.node, controller, value)) {
            event->offset = std::min(offset, frames_);
            engine_->pass_on(link.node, *event);
        } else {
            engine_->send_midi_control(link.node, controller, value, std::min(offset, frames_));
        }
    }

    /// Whether it leads to the output, and from there out of the module around this song.
    [[nodiscard]] bool leaves(const RenderPlan::Output& link) const noexcept {
        return engine_->surroundings_.events != nullptr &&
               engine_->song_->plan.nodes()[link.node].slot == 0;
    }

    template <typename Function> void for_each(std::uint32_t port, Function function) noexcept {
        auto links = links_;
        if (port != all_ports) {
            const auto link = std::ranges::lower_bound(links_, port, {}, &RenderPlan::Output::port);
            if (link == links_.end() || link->port != port) {
                return;
            }
            links = links_.subspan(static_cast<std::size_t>(link - links_.begin()), 1);
        }
        for (const auto& link : links) {
            if (link.node != RenderPlan::Output::not_rendered &&
                (engine_->song_->nodes[link.node].module || leaves(link))) {
                function(link);
            }
        }
    }

    Engine* engine_;
    const Node* node_;
    std::span<const RenderPlan::Output> links_;
    std::span<const std::uint32_t> note_ports_;
    std::uint32_t slot_;
    std::uint32_t frames_;
};

class Engine::Recording final : public modules::SoundOutput {
public:
    Recording(SoundRecorder& recorder, std::uint32_t slot, std::uint32_t& take) noexcept
        : recorder_(&recorder), slot_(slot), take_(&take) {}

    void begin(const modules::SoundFormat& format) noexcept override {
        end();
        *take_ = recorder_->begin(slot_, format);
    }
    void add(const float* left, const float* right, std::uint32_t frames,
             std::uint32_t stride) noexcept override {
        if (*take_ != 0) {
            recorder_->add(*take_, left, right, frames, stride);
        }
    }
    void end() noexcept override {
        if (const auto take = std::exchange(*take_, 0U); take != 0) {
            recorder_->end(take);
        }
    }

private:
    SoundRecorder* recorder_;
    std::uint32_t slot_;
    std::uint32_t* take_;
};

Engine::Update::Update(std::unique_ptr<Song> song) : song_(std::move(song)) {}
Engine::Update::~Update() = default;

Engine::Song::Song(std::shared_ptr<const core::Project> source, std::uint32_t seed)
    : project(std::move(source)), sequencer(project, seed), plan(RenderPlan::compile(*project)),
      nodes(plan.nodes().size()), node_of_module(project->modules.size(), not_rendered),
      volume(static_cast<std::int32_t>(std::min(project->global_volume, max_global_volume))),
      meters(std::make_shared<Meters>(project->modules.size())) {
    for (const auto& module : project->modules) {
        flags.push_back(module ? module->flags : 0);
        midi.push_back(module ? ModuleMidi::Settings(module->midi_output) : ModuleMidi::Settings());
    }
}

void Engine::Song::update_flags() noexcept {
    using core::Module;
    const bool any_solo = std::any_of(flags.begin(), flags.end(), [](std::uint32_t module) {
        return (module & Module::flag_solo) != 0;
    });
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto slot = plan.nodes()[i].slot;
        if (slot == 0) {
            continue;
        }
        // Solo overrides mute, and silences other synths. Effects stay on, so that the solo
        // module is heard through them.
        auto& node = nodes[i];
        const bool solo = (flags[slot] & Module::flag_solo) != 0;
        // Of a module that sends events, one hears the modules that it plays.
        const auto inputs = plan.inputs(plan.nodes()[i]);
        const bool played = std::any_of(inputs.begin(), inputs.end(), [&](std::uint32_t input) {
            return nodes[input].solo && nodes[input].sends_events;
        });
        node.solo = solo || played;
        const bool bypass = (flags[slot] & Module::flag_bypass) != 0;
        const bool mute = (flags[slot] & Module::flag_mute) != 0;
        if (any_solo && (solo || node.synth)) {
            node.muted = !node.solo || (mute && !solo);
        } else {
            node.muted = mute;
        }
        // Without sound of its own, there is nothing that could replace it. Neither is there if the
        // sound comes or goes by way of a delay.
        const auto& entry = plan.nodes()[i];
        const bool silent = node.synth || !node.has_sound || entry.delayed || entry.gets_delayed;
        node.muted = node.muted || (bypass && silent);
        node.bypassed = bypass && !silent;
    }
}

Engine::Engine(std::shared_ptr<const core::Project> project, const EngineConfig& config)
    : seed_(config.seed), sample_rate_(std::clamp(config.sample_rate, EngineConfig::min_sample_rate,
                                                  EngineConfig::max_sample_rate)),
      ramp_(config.smoothing ? sample_rate_ / smoothing_divisor : 0),
      delay_(sample_rate_ / delays_per_second), max_block_(std::min(max_chunk, delay_)),
      history_size_(delay_ + max_block_), metering_(config.metering),
      max_queued_(config.songs > 1 ? max_events / inner_song_divisor : max_events),
      max_sent_(config.songs > 1 ? max_sent_events / inner_song_divisor : max_sent_events),
      metronome_(sample_rate_) {
    info_ = {
        .sample_rate = sample_rate_,
        .max_frames = max_chunk,
        .smoothing_frames = ramp_,
        .noise = config.noise ? config.noise : make_noise(config.seed),
        .songs = config.songs,
        .inside_effect = config.inside_effect,
        .create = create_module,
    };
    queue_.reserve(max_queued_);
    sorted_events_.resize(max_queued_);
    sent_.reserve(max_sent_);
    sent_order_.reserve(max_sent_);
    all_events_.resize(max_queued_ + max_sent_);
    song_ = prepare(std::move(project));
    song_->sequencer.set_loop(config.loop);
    song_->sequencer.set_ends_other_notes(config.songs <= 1);
    for (auto& node : song_->nodes) {
        set_gain(node, 0);
    }
    volume_.set(song_->volume, 0);
    tick_length_ = tick_length(sample_rate_, song_->sequencer.bpm());
}

Engine::~Engine() = default;

std::unique_ptr<Engine::Update>
Engine::prepare_update(std::shared_ptr<const core::Project> project) {
    return std::unique_ptr<Update>(new Update(prepare(std::move(project))));
}

const Sequencer& Engine::sequencer() const noexcept { return song_->sequencer; }
Sequencer& Engine::sequencer() noexcept { return song_->sequencer; }

std::unique_ptr<Engine::Song> Engine::prepare(std::shared_ptr<const core::Project> project) {
    auto song = std::make_unique<Song>(std::move(project), seed_);
    const auto& modules = song->project->modules;
    std::vector<Slot> slots(modules.size());
    issues_.clear();
    for (std::size_t i = 0; i < song->nodes.size(); ++i) {
        const auto slot = song->plan.nodes()[i].slot;
        song->node_of_module[slot] = static_cast<std::uint32_t>(i);
        if (slot == 0) {
            continue;
        }
        const auto& source = *modules[slot];
        const core::Module* earlier = nullptr;
        if (slot < newest_slots_.size() && newest_slots_[slot].available) {
            const auto& candidate = *newest_project_->modules[slot];
            if (candidate.type == source.type && candidate.data == source.data) {
                earlier = &candidate;
                slots[slot] = newest_slots_[slot];
            }
        }
        prepare_module(*song, static_cast<std::uint32_t>(i), source, earlier, slots[slot]);
        if (info_.songs > 1 && !source.midi_output.port.empty()) {
            report("MIDI output doesn't work inside a MetaModule");
        }

        auto& node = song->nodes[i];
        // A module of another kind that plays notes counts as a synth if nothing feeds it.
        node.synth =
            node.module && (node.module->descriptor().category == modules::Category::synth ||
                            (node.module->descriptor().accepts_notes &&
                             node.module->descriptor().category != modules::Category::effect &&
                             node.module->descriptor().audio_outputs > 0 &&
                             song->plan.inputs(song->plan.nodes()[i]).empty()));
        node.has_sound = !node.module || node.module->descriptor().audio_outputs > 0;
        node.sends_events = node.module && node.module->descriptor().sends_events;
        node.sends_notes = node.module && node.module->descriptor().sends_notes;
        if (song->plan.nodes()[i].delayed) {
            node.history.resize(modules::max_channels * std::size_t{history_size_});
        }
        if (node.continues) {
            node.module.reset(); // apply() moves the one that is playing here.
        }
    }
    song->update_flags();
    find_note_links(*song);
    if (song->nodes.empty()) {
        report("there is no output module");
    }
    if (song->plan.dropped_links() > 0) {
        report(
            std::format("{} links ignored because they form a loop", song->plan.dropped_links()));
    }
    if (song->sequencer.dropped_patterns() > 0) {
        report(std::format("{} patterns ignored because there are too many at once",
                           song->sequencer.dropped_patterns()));
    }
    newest_project_ = song->project;
    newest_slots_ = std::move(slots);
    newest_note_links_ = song->note_links;
    meters_ = song->meters;
    if (metering_) {
        if (!signals_ || !signals_->has_room(modules.size())) {
            signals_ = std::make_shared<Signals>(modules.size());
        }
        song->signals = signals_;
    }
    return song;
}

void Engine::find_note_links(Song& song) const {
    const auto nodes = song.plan.nodes();
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (song.nodes[i].sends_notes) {
            for (const auto& output : song.plan.outputs(i)) {
                if (output.node != RenderPlan::Output::not_rendered && output.controller == 0) {
                    song.note_links.push_back(
                        {nodes[i].slot, output.port, nodes[output.node].slot});
                }
            }
        }
    }
    std::ranges::sort(song.note_links);
    for (const auto& link : newest_note_links_) {
        const auto node_of = [&](std::uint32_t slot) {
            return slot < song.node_of_module.size() ? song.node_of_module[slot] : not_rendered;
        };
        const auto from = node_of(link.from);
        const auto to = node_of(link.to);
        if (to != not_rendered && (from == not_rendered || !song.nodes[from].continues ||
                                   !std::ranges::binary_search(song.note_links, link))) {
            song.cut_off.push_back(to);
        }
    }
    std::ranges::sort(song.cut_off);
    song.cut_off.erase(std::unique(song.cut_off.begin(), song.cut_off.end()), song.cut_off.end());
}

void Engine::report(std::string issue) {
    if (std::find(issues_.begin(), issues_.end(), issue) == issues_.end()) {
        issues_.push_back(std::move(issue));
    }
}

/// Creates the module even if an earlier one goes on, because it knows the controllers. Only a new
/// module gets its data and is prepared, which is the slow part.
void Engine::prepare_module(Song& song, std::uint32_t number_of_node, const core::Module& source,
                            const core::Module* earlier, Slot& slot) {
    auto& node = song.nodes[number_of_node];
    node.module = create_module(source.type);
    slot.available = node.module != nullptr;
    if (!node.module) {
        report(std::format("module type \"{}\" isn't available and stays silent", source.type));
        return;
    }
    const auto load_data = [&] {
        std::vector<modules::DataBlock> blocks;
        for (const auto& data : source.data) {
            blocks.push_back({data.index, data.bytes});
        }
        node.module->load_data(blocks, slot.data_issues);
    };
    // These modules need their data first. One that goes on hasn't changed its list.
    const bool from_data = node.module->descriptor().controllers_from_data;
    if (from_data && !earlier) {
        load_data();
        slot.controllers = node.module->shared_controllers();
    }
    const std::span<const modules::ControllerInfo> controllers =
        slot.controllers ? slot.controllers->infos : node.module->controllers();
    const auto value_in = [](const core::Module& module, const modules::ControllerInfo& info) {
        const auto value = stored_value(module, info);
        return info.contains(value) ? value : info.initial;
    };
    if (earlier && std::ranges::any_of(controllers, [&](const auto& info) {
            const bool needs_prepare =
                info.needs_prepare ||
                (info.prepare_block != 0 &&
                 std::ranges::any_of(source.data, [&](const core::ModuleData& data) {
                     return data.index == info.prepare_block;
                 }));
            return needs_prepare && value_in(source, info) != value_in(*earlier, info);
        })) {
        earlier = nullptr;
        slot.data_issues.clear();
        if (from_data) {
            load_data();
        }
    }
    node.continues = earlier != nullptr;
    for (std::size_t i = 0; i < controllers.size(); ++i) {
        const auto& info = controllers[i];
        if (info.sunvox_number != 0) {
            node.controllers[info.sunvox_number] = static_cast<std::uint8_t>(i + 1);
        }
        const auto value = value_in(source, info);
        if (const auto stored = stored_value(source, info); !info.contains(stored)) {
            report(std::format("{}: {} {} isn't supported; using {}", source.type, info.name,
                               stored, info.initial));
        }
        if (!earlier) {
            node.module->set_controller(i, value);
        } else if (value_in(*earlier, info) != value) {
            song.changes.push_back({number_of_node, static_cast<std::uint16_t>(i), value});
        }
    }
    for (std::size_t number = 1; number <= std::min<std::size_t>(source.controllers.size(), 255);
         ++number) {
        if (node.controllers[number] == 0) {
            report(std::format("{}: controller {} isn't supported", source.type, number));
        }
    }
    if (!earlier) {
        if (!from_data) {
            load_data();
        }
        auto info = info_;
        info.seed =
            modules::mix_bits(std::uint64_t{seed_} << 32U | song.plan.nodes()[number_of_node].slot);
        node.module->prepare(info);
        for (auto& issue : node.module->issues()) {
            slot.data_issues.push_back(std::move(issue));
        }
    }
    for (const auto& issue : slot.data_issues) {
        report(std::format("{}: {}", source.type, issue));
    }
}

void Engine::set_gain(Node& node, std::uint32_t ramp) noexcept {
    node.gain.set(node.muted ? 0 : unity_gain, ramp);
    node.dry.set(node.bypassed ? unity_gain : 0, ramp);
}

void Engine::apply(Update& update) noexcept {
    if (!queue_.empty()) {
        process(0); // These events belong to the old nodes.
    }
    song_.swap(update.song_);
    auto& earlier = *update.song_;
    // Flags may come from an effect, so each stays unless the edit changed it.
    for (std::size_t i = 0; i < std::min(song_->flags.size(), earlier.flags.size()); ++i) {
        const auto& module = song_->project->modules[i];
        const auto& before = earlier.project->modules[i];
        if (module && before && module->type == before->type) {
            const auto changed = module->flags ^ before->flags;
            song_->flags[i] = (module->flags & changed) | (earlier.flags[i] & ~changed);
            song_->midi[i].continue_from(earlier.midi[i]);
        }
    }
    midi_.end_notes(
        [&](std::uint32_t slot) {
            return slot >= song_->midi.size() || slot >= earlier.midi.size() ||
                   !song_->midi[slot].same_target(earlier.midi[slot]);
        },
        offset_);
    song_->update_flags();
    flags_changed_ = false;
    for (std::size_t i = 0; i < song_->nodes.size(); ++i) {
        auto& node = song_->nodes[i];
        if (node.continues) {
            auto& before = earlier.nodes[earlier.node_of_module[song_->plan.nodes()[i].slot]];
            node.module.swap(before.module);
            if (!node.history.empty() && !before.history.empty()) {
                node.history.swap(before.history);
            }
            node.gain = before.gain;
            node.dry = before.dry;
            node.take = std::exchange(before.take, 0U);
            set_gain(node, ramp_);
        } else {
            set_gain(node, 0);
        }
    }
    for (auto& node : earlier.nodes) {
        // Its module is gone, so nobody else ends this.
        if (const auto take = std::exchange(node.take, 0U);
            take != 0 && sound_recorder_ != nullptr) {
            sound_recorder_->end(take);
        }
    }
    volume_.set(song_->volume, ramp_);
    for (const auto node : song_->cut_off) {
        if (song_->nodes[node].module) {
            queue(node, {.type = modules::EventType::all_notes_off});
        }
    }
    song_->sequencer.continue_from(earlier.sequencer, *this);
    for (const auto& change : song_->changes) {
        queue(change.node, {.type = modules::EventType::controller,
                            .controller = change.controller,
                            .value = change.value});
    }
    // The current tick keeps its length, even if the tempo is another.
}

void Engine::start(std::int64_t line) noexcept {
    silence();
    std::ranges::for_each(song_->midi, &ModuleMidi::Settings::reset);
    song_->sequencer.start(line);
    tick_length_ = current_tick_length();
    position_ = tick_length_; // The first tick is due at once.
    ticks_ = 0;
}

void Engine::start_pattern(std::size_t slot) noexcept {
    silence();
    std::ranges::for_each(song_->midi, &ModuleMidi::Settings::reset);
    song_->sequencer.start_pattern(slot);
    tick_length_ = current_tick_length();
    position_ = tick_length_;
    ticks_ = 0;
}

void Engine::set_next_pattern(std::size_t slot) noexcept {
    song_->sequencer.set_next_pattern(slot);
}

std::uint32_t Engine::current_tick_length() const noexcept {
    const auto bpm = song_->sequencer.bpm();
    if (outer_tick_length_) {
        return *outer_tick_length_;
    }
    // The exact length, unless the song has changed its tempo since.
    return outer_timing_ && outer_timing_->bpm == bpm ? outer_timing_->tick_length
                                                      : tick_length(sample_rate_, bpm);
}

void Engine::restart(std::int64_t line) noexcept {
    song_->sequencer.stop(*this);
    song_->sequencer.restart(line);
    tick_length_ = current_tick_length();
    position_ = tick_length_;
    starting_ = true;
}

void Engine::jump_now(std::int64_t line) noexcept {
    song_->sequencer.jump_now(line);
    position_ = tick_length_;
    starting_ = true;
}

void Engine::change_tick_length() noexcept {
    tick_length_ = current_tick_length();
    if (starting_) {
        position_ = tick_length_;
    }
}

void Engine::set_bpm(std::int32_t bpm) noexcept {
    song_->sequencer.change_bpm(bpm);
    change_tick_length();
}

void Engine::receive(const modules::Event& event) noexcept {
    using modules::EventType;
    auto copy = event;
    copy.offset = 0;
    const auto deliver = [&](std::size_t module) {
        const auto node =
            module < song_->node_of_module.size() ? song_->node_of_module[module] : not_rendered;
        if (module == 0 || node == not_rendered || !song_->nodes[node].module) {
            return;
        }
        if (copy.type == EventType::note_on || copy.type == EventType::pitch) {
            const auto tuning = song_->sequencer.tuning_of(static_cast<std::int64_t>(module));
            copy.value = std::clamp(copy.value - tuning, -modules::pitch_base, modules::pitch_base);
        }
        queue(node, copy);
    };
    if (copy.type == EventType::all_notes_off) {
        deliver(input_module_);
        while (received_count_ != 0) { // They can be in another module.
            receive({.type = EventType::note_off, .note = received_.front().outside});
        }
        return;
    }
    const auto end = received_.begin() + static_cast<std::ptrdiff_t>(received_count_);
    if (copy.type == EventType::note_on) {
        if (received_count_ == received_.size()) {
            const auto oldest = received_.front();
            receive({.type = EventType::note_off, .note = oldest.outside});
        }
        // What another module sends has the lane of the note that caused it, but not its place.
        const auto lane = (event.note & live_note) != 0 ? modules::live_lane : event.lane;
        song_->sequencer.release_lane(lane, input_module_, *this);
        copy.note = modules::mix_bits(event.note) | live_note; // Not one of the patterns' notes.
        received_[received_count_++] = {event.note, copy.note, lane, input_module_};
        deliver(input_module_);
        return;
    }
    const auto note = std::find_if(received_.begin(), end, [&](const ReceivedNote& candidate) {
        return candidate.outside == event.note;
    });
    if (note == end) {
        return;
    }
    copy.note = note->inside;
    if (!note->replaced) {
        deliver(note->module);
    }
    if (copy.type == EventType::note_off) {
        if (note->replaced) {
            song_->sequencer.release_lane(note->lane, note->module, *this);
        }
        std::move(note + 1, end, note);
        --received_count_;
    }
}

void Engine::replace_received(const modules::Event& event, std::size_t module) noexcept {
    for (auto& note : std::span(received_).first(received_count_)) {
        if (note.lane != event.lane || note.module != module || note.replaced) {
            continue;
        }
        note.replaced = true;
        if (const auto node = song_->node_of_module[module]; node != not_rendered) {
            queue(node, {.type = modules::EventType::note_off, .note = note.inside});
        }
    }
}

void Engine::control(std::size_t module, std::uint8_t controller, std::int32_t value,
                     std::int32_t automation) noexcept {
    const auto node =
        module < song_->node_of_module.size() ? song_->node_of_module[module] : not_rendered;
    if (node == not_rendered) {
        return;
    }
    if (auto event = controller_event(node, controller, 0)) {
        const auto& info = song_->nodes[node].module->controllers()[event->controller];
        event->value = std::clamp(value, info.min, info.limit());
        event->automation = automation;
        queue(node, *event);
    }
}

void Engine::set_volume(std::int32_t volume, bool at_once) noexcept {
    volume_.set(std::clamp(volume, 0, static_cast<std::int32_t>(max_global_volume)),
                at_once ? 0 : ramp_);
}

void Engine::follow(const modules::Timing& timing) noexcept {
    if (outer_timing_ && outer_timing_->tick_length == timing.tick_length &&
        outer_timing_->ticks_per_line == timing.ticks_per_line) {
        return;
    }
    const OuterTiming now{timing.tick_length, timing.ticks_per_line,
                          nearest_bpm(sample_rate_, timing.tick_length)};
    // A length that wanders a little, as with a MIDI clock, isn't another tempo.
    const bool changed = !outer_timing_ || outer_timing_->bpm != now.bpm ||
                         outer_timing_->ticks_per_line != now.ticks_per_line;
    outer_timing_ = now;
    if (changed) {
        song_->sequencer.change_bpm(now.bpm);
        song_->sequencer.change_ticks_per_line(
            static_cast<std::int32_t>(std::min(now.ticks_per_line, 65535U)));
    }
    change_tick_length();
}

void Engine::set_tick_length(std::optional<std::uint32_t> length) noexcept {
    outer_tick_length_ = length ? std::optional(std::max(*length, frame)) : std::nullopt;
}

double Engine::ticks_since_start() const noexcept {
    return std::max(static_cast<double>(ticks_ - 1) +
                        static_cast<double>(position_) / static_cast<double>(tick_length_),
                    0.0);
}

void Engine::stop() noexcept { song_->sequencer.stop(*this); }

void Engine::end_all_notes() noexcept {
    received_count_ = 0;
    send_to_all({.type = modules::EventType::all_notes_off});
}

void Engine::silence() noexcept {
    received_count_ = 0;
    send_to_all({.type = modules::EventType::stop});
}

void Engine::set_loop(bool loop) noexcept { song_->sequencer.set_loop(loop); }

void Engine::note_on(std::size_t module, std::uint8_t key, std::int32_t velocity, std::int32_t bend,
                     modules::NoteId note) noexcept {
    if (module >= song_->node_of_module.size() ||
        !song_->sequencer.playable(static_cast<std::int64_t>(module))) {
        return;
    }
    const auto pitch = song_->sequencer.pitch_of(static_cast<std::int32_t>(module),
                                                 {.note = static_cast<std::uint8_t>(key + 1)});
    send(module, {.type = modules::EventType::note_on,
                  .value = std::min(pitch - bend, modules::pitch_base),
                  .velocity = std::clamp(velocity, 0, modules::max_velocity),
                  .note = note,
                  .key = key,
                  .lane = modules::live_lane | key});
    report_performed(
        {.type = Performed::Type::note_on,
         .number = key,
         .value = static_cast<std::uint16_t>(std::clamp(velocity, 0, modules::max_velocity)),
         .module = static_cast<std::uint32_t>(module),
         .note = note,
         .bend = bend});
}

void Engine::bend_note(std::size_t module, std::uint8_t key, std::int32_t bend,
                       modules::NoteId note) noexcept {
    if (module >= song_->node_of_module.size()) {
        return;
    }
    const auto pitch = song_->sequencer.pitch_of(static_cast<std::int32_t>(module),
                                                 {.note = static_cast<std::uint8_t>(key + 1)});
    send(module, {.type = modules::EventType::pitch,
                  .value = std::min(pitch - bend, modules::pitch_base),
                  .note = note});
}

void Engine::change_velocity(std::size_t module, std::int32_t velocity,
                             modules::NoteId note) noexcept {
    send(module, {.type = modules::EventType::velocity,
                  .velocity = std::clamp(velocity, 0, modules::max_velocity),
                  .note = note});
}

void Engine::note_off(std::size_t module, modules::NoteId note) noexcept {
    send(module, {.type = modules::EventType::note_off, .note = note});
    report_performed({.type = Performed::Type::note_off,
                      .module = static_cast<std::uint32_t>(module),
                      .note = note});
}

void Engine::automate(std::size_t module, std::uint8_t controller, std::uint16_t value) noexcept {
    automate(module, controller, value, false, 0);
    report_performed({.type = Performed::Type::controller,
                      .number = controller,
                      .value = value,
                      .module = static_cast<std::uint32_t>(module)});
}

void Engine::report_performed(Performed performed) noexcept {
    if (performance_ != nullptr && song_->sequencer.playing()) {
        performed.position = position();
        performance_->add(performed);
    }
}

SongPosition Engine::position() const noexcept {
    const auto& sequencer = song_->sequencer;
    const auto tick = static_cast<std::uint64_t>(std::max(sequencer.tick_in_line(), 0));
    const auto ticks = static_cast<std::uint64_t>(sequencer.ticks_per_line());
    // After a start, and at the end of a tick, the next one is due but hasn't begun.
    const auto done = tick * tick_length_ + std::min(position_, tick_length_);
    const auto part = done * SongPosition::parts / (ticks * tick_length_);
    if (part >= SongPosition::parts) {
        return {.line = sequencer.line() + 1};
    }
    return {.line = sequencer.line(), .part = static_cast<std::uint32_t>(part)};
}

void Engine::render_stem(const Stem& stem, std::size_t start,
                         std::span<const float> volumes) const noexcept {
    const auto left = stem.left.subspan(start, volumes.size());
    const auto right = stem.right.subspan(start, volumes.size());
    const auto number = stem.module < song_->node_of_module.size()
                            ? song_->node_of_module[stem.module]
                            : not_rendered;
    if (number == not_rendered || song_->nodes[number].channels == 0 ||
        song_->plan.nodes()[number].delayed) {
        std::ranges::fill(left, 0.0F);
        std::ranges::fill(right, 0.0F);
        return;
    }
    const auto& node = song_->nodes[number];
    const auto& from_right = node.output[node.channels - 1];
    for (std::size_t i = 0; i < volumes.size(); ++i) {
        left[i] = node.output[0][i] * volumes[i] / unity_volume;
        right[i] = from_right[i] * volumes[i] / unity_volume;
    }
}

void Engine::render(std::span<float> left, std::span<float> right,
                    std::span<const Stem> stems) noexcept {
    Channel volumes{};
    const std::size_t total = std::min(left.size(), right.size());
    std::size_t done = 0;
    // Where delayed notes are due, within the tick.
    const auto next_delay = [&] {
        const std::uint32_t part = song_->sequencer.next_delay();
        return part == Sequencer::tick_parts
                   ? not_rendered
                   : static_cast<std::uint32_t>(std::uint64_t{tick_length_} * part /
                                                Sequencer::tick_parts);
    };
    const auto play_delayed = [&] {
        while (position_ >= next_delay()) {
            song_->sequencer.play_delayed(*this);
        }
    };
    while (done < total) {
        play_delayed();
        if (position_ >= tick_length_) {
            // More than one can be due if the tempo has changed within the tick. SunVox plays one.
            position_ %= tick_length_;
            starting_ = false;
            song_->sequencer.tick(*this);
            ++ticks_;
            if (song_->sequencer.playing() && song_->sequencer.tick_in_line() == 0) {
                metronome_.line_begins(song_->sequencer.line());
            }
            tick_length_ = current_tick_length();
            position_ %= tick_length_;
            play_delayed();
        }
        // At least one: ticks aren't shorter than a frame, and the position is within one.
        const std::uint32_t until_event =
            (std::min(tick_length_, next_delay()) - position_ + frame - 1) / frame;
        const auto frames = static_cast<std::uint32_t>(
            std::min<std::size_t>({total - done, max_block_, until_event}));
        process(frames);
        for (std::uint32_t i = 0; i < frames; ++i) {
            const float volume = volume_.next();
            volumes[i] = volume;
            left[done + i] = mix_[0][i] * volume / unity_volume;
            right[done + i] = mix_[1][i] * volume / unity_volume;
        }
        for (const auto& stem : stems) {
            render_stem(stem, done, std::span(volumes).first(frames));
        }
        if (watching_) {
            record_signals(left.data() + done, right.data() + done, frames);
        }
        metronome_.add(left.data() + done, right.data() + done, frames);
        position_ += frames * frame;
        done += frames;
        offset_ += frames;
    }
}

void Engine::process(std::uint32_t frames) noexcept {
    if (std::exchange(flags_changed_, false)) {
        song_->update_flags();
        for (auto& node : song_->nodes) {
            set_gain(node, ramp_);
        }
    }
    // Group the events by node, keeping their order.
    std::size_t first = 0;
    for (auto& node : song_->nodes) {
        node.first_event = first;
        first += node.event_count;
        node.event_count = 0;
    }
    for (const auto& queued : queue_) {
        auto& node = song_->nodes[queued.node];
        sorted_events_[node.first_event + node.event_count++] = queued.event;
        if (queued.event.type == modules::EventType::stop) {
            // Before any node runs, because those that hear it may come first.
            std::ranges::fill(node.history, 0.0F);
        }
    }
    queue_.clear();

    using Clock = std::chrono::steady_clock;
    auto before = metering_ ? Clock::now() : Clock::time_point{};
    if (metering_) {
        song_->meters->frames.fetch_add(frames, std::memory_order_relaxed);
    }
    auto outside = surroundings_.outside;
    for (auto& channel : outside) {
        channel = channel != nullptr ? channel + offset_ : nullptr;
    }
    for (std::size_t n = 0; n < song_->nodes.size(); ++n) {
        auto& node = song_->nodes[n];
        const bool has_events = node.event_count > 0 || node.first_sent != no_event;
        if (node.module && (frames > 0 || has_events)) {
            if (node.module->descriptor().audio_inputs > 0 || !node.dry.off()) {
                mix_inputs(n, frames);
            }
            Output output(*this, n, frames);
            std::optional<Recording> recording;
            if (sound_recorder_ != nullptr) {
                recording.emplace(*sound_recorder_, song_->plan.nodes()[n].slot, node.take);
            }
            const auto links = node.module->descriptor().separate_inputs
                                   ? separate_inputs(n)
                                   : std::span<const modules::InputLink>{};
            node.channels = node.module->process({
                .frames = frames,
                .timing = {.tick_length = tick_length_,
                           .ticks_per_line =
                               static_cast<std::uint32_t>(song_->sequencer.ticks_per_line()),
                           .playing = song_->sequencer.playing()},
                .inputs = {mix_[0].data(), mix_[1].data()},
                .outputs = {node.output[0].data(), node.output[1].data()},
                .events = collect_events(node),
                .event_output = node.sends_events ? &output : nullptr,
                .links = links,
                .outside = outside,
                .sound_output = recording ? &*recording : nullptr,
            });
            record_history(node, frames);
            apply_bypass(node, frames);
            apply_gain(node, frames);
            if (metering_) {
                const auto now = Clock::now();
                const std::chrono::nanoseconds time = now - before;
                song_->meters->nanoseconds[song_->plan.nodes()[n].slot].fetch_add(
                    static_cast<std::uint64_t>(time.count()), std::memory_order_relaxed);
                before = now;
            }
        }
        node.event_count = 0;
        node.first_sent = no_event;
    }
    sent_.clear();
    history_position_ = (history_position_ + frames) % history_size_;
    // The output is the last node, so this leaves the final mix in place.
    if (song_->nodes.empty()) {
        mix_ = {};
    } else {
        mix_inputs(song_->nodes.size() - 1, frames);
    }
}

void Engine::record_signals(const float* left, const float* right, std::uint32_t frames) noexcept {
    auto& signals = *song_->signals;
    for (std::size_t n = 0; n < song_->nodes.size(); ++n) {
        const auto& node = song_->nodes[n];
        const auto slot = song_->plan.nodes()[n].slot;
        if (slot == 0) {
            signals.add(slot, left, right, frames);
        } else if (node.channels == 0) {
            signals.add(slot, nullptr, nullptr, frames);
        } else {
            signals.add(slot, node.output[0].data(), node.output[node.channels - 1].data(), frames);
        }
    }
    signals.finish(frames);
}

void Engine::apply_bypass(Node& node, std::uint32_t frames) noexcept {
    if (node.dry.off()) {
        return;
    }
    // The module still ran, so it can return in the middle of its sound.
    if (node.channels == 0) {
        std::fill_n(node.output[0].begin(), frames, 0.0F);
    }
    if (node.channels < 2) {
        std::copy_n(node.output[0].begin(), frames, node.output[1].begin());
    }
    node.channels = 2;
    for (std::uint32_t i = 0; i < frames; ++i) {
        const float dry = node.dry.next() / static_cast<float>(unity_gain);
        for (std::size_t c = 0; c < mix_.size(); ++c) {
            node.output[c][i] = node.output[c][i] * (1.0F - dry) + mix_[c][i] * dry;
        }
    }
}

void Engine::apply_gain(Node& node, std::uint32_t frames) noexcept {
    if (node.gain.settled()) {
        if (node.gain.off()) {
            node.channels = 0; // It still ran, so it can be unmuted in the middle of a note.
        }
        return;
    }
    for (std::uint32_t i = 0; i < frames; ++i) {
        const float gain = node.gain.next() / static_cast<float>(unity_gain);
        for (unsigned c = 0; c < node.channels; ++c) {
            node.output[c][i] *= gain;
        }
    }
}

std::span<const modules::InputLink> Engine::separate_inputs(std::size_t node) noexcept {
    links_ = {};
    std::size_t count = 0;
    const auto& entry = song_->plan.nodes()[node];
    const auto inputs = song_->plan.inputs(entry);
    const auto places = song_->plan.input_links(entry);
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        const std::size_t place = places[i];
        if (place >= links_.size() || song_->plan.nodes()[inputs[i]].delayed) {
            continue;
        }
        const auto& source = song_->nodes[inputs[i]];
        for (std::size_t c = 0; c < modules::max_channels; ++c) {
            links_[place][c] = source.channels == 0
                                   ? silence_.data()
                                   : source.output[source.channels == 1 ? 0 : c].data();
        }
        count = std::max(count, place + 1);
    }
    return std::span(links_).first(count);
}

void Engine::record_history(Node& node, std::uint32_t frames) noexcept {
    if (node.history.empty()) {
        return;
    }
    for (std::size_t c = 0; c < modules::max_channels; ++c) {
        const auto& from = node.output[node.channels == 1 ? 0 : c];
        const std::size_t start = c * history_size_;
        for (std::uint32_t i = 0; i < frames; ++i) {
            float value = node.channels == 0 ? 0.0F : from[i];
            // What isn't a number would go round for ever.
            value = std::isfinite(value) ? modules::without_denormals(value) : 0.0F;
            node.history[start + (history_position_ + i) % history_size_] = value;
        }
    }
}

void Engine::mix_history(std::uint32_t source, std::uint32_t frames) noexcept {
    for (std::size_t c = 0; c < mix_.size(); ++c) {
        if (source == RenderPlan::no_node || song_->nodes[source].history.empty()) {
            std::fill_n(mix_[c].begin(), frames, 0.0F);
            continue;
        }
        const auto& history = song_->nodes[source].history;
        const std::size_t start = c * history_size_;
        const std::uint32_t first = history_position_ + history_size_ - delay_;
        for (std::uint32_t i = 0; i < frames; ++i) {
            mix_[c][i] = history[start + (first + i) % history_size_];
        }
    }
}

void Engine::mix_inputs(std::size_t node, std::uint32_t frames) noexcept {
    if (const auto& entry = song_->plan.nodes()[node]; entry.gets_delayed) {
        mix_history(entry.delayed_input, frames);
        return;
    }
    for (auto& channel : mix_) {
        std::fill_n(channel.begin(), frames, 0.0F);
    }
    for (const auto input : song_->plan.inputs(song_->plan.nodes()[node])) {
        const auto& source = song_->nodes[input];
        if (source.channels == 0 || song_->plan.nodes()[input].delayed) {
            continue;
        }
        for (std::size_t c = 0; c < mix_.size(); ++c) {
            const auto& from = source.output[source.channels == 1 ? 0 : c];
            for (std::uint32_t i = 0; i < frames; ++i) {
                mix_[c][i] += from[i];
            }
        }
    }
    if (input_module_ != 0 && song_->plan.nodes()[node].slot == input_module_) {
        for (std::size_t c = 0; c < mix_.size(); ++c) {
            if (const auto* const from = surroundings_.inputs[c]; from != nullptr) {
                for (std::uint32_t i = 0; i < frames; ++i) {
                    mix_[c][i] += from[offset_ + i];
                }
            }
        }
    }
    for (auto& channel : mix_) {
        for (std::uint32_t i = 0; i < frames; ++i) {
            channel[i] = std::clamp(channel[i], -max_level, max_level);
        }
    }
}

void Engine::send(std::size_t module, const modules::Event& original) noexcept {
    auto event = original;
    if (transposition_ != 0 &&
        (event.type == modules::EventType::note_on || event.type == modules::EventType::pitch)) {
        event.value =
            std::clamp(event.value - transposition_, -modules::pitch_base, modules::pitch_base);
        event.key = std::clamp(event.key + transposition_ / 256, 0, 127);
    }
    if (event.type == modules::EventType::note_on || event.type == modules::EventType::velocity) {
        event.velocity = event.velocity * velocity_scale_ / modules::max_velocity;
    }
    if (received_count_ != 0 && event.type == modules::EventType::note_on) {
        replace_received(event, module);
    }
    if (module == 0 && surroundings_.events != nullptr) {
        event.offset = offset_;
        if (event.note != 0) {
            event.note = modules::mix_bits(event.note); // Not one that a module sends.
        }
        surroundings_.events->send(modules::EventOutput::all_ports, event);
        return;
    }
    const auto node =
        module < song_->node_of_module.size() ? song_->node_of_module[module] : not_rendered;
    // A module that doesn't reach the output isn't heard, so it needs no events.
    if (node != not_rendered && song_->nodes[node].module) {
        queue(node, event);
    }
}

void Engine::send_to_all(const modules::Event& event) noexcept {
    for (std::size_t i = 0; i < song_->nodes.size(); ++i) {
        if (song_->nodes[i].module) {
            queue(static_cast<std::uint32_t>(i), event);
        }
    }
}

void Engine::automate(std::size_t module, std::uint8_t controller, std::uint16_t value, bool voice,
                      modules::NoteId note) noexcept {
    if (module == 0 && surroundings_.events != nullptr) {
        surroundings_.events->automate(modules::EventOutput::all_ports, controller,
                                       std::min<std::int32_t>(value, modules::automation_max),
                                       offset_);
        return;
    }
    const auto node =
        module < song_->node_of_module.size() ? song_->node_of_module[module] : not_rendered;
    if (node == not_rendered) {
        return;
    }
    auto event = controller_event(node, controller, value);
    if (!event) {
        send_midi_control(node, controller, value, 0);
        return;
    }
    if (voice && song_->nodes[node].module->controllers()[event->controller].scope ==
                     modules::Scope::voice) {
        if (note == 0) {
            return;
        }
        event->type = modules::EventType::voice_controller;
        event->note = note;
    }
    queue(node, *event);
}

std::optional<modules::Event> Engine::controller_event(std::uint32_t node, std::uint8_t controller,
                                                       std::int32_t value) const noexcept {
    const auto& target = song_->nodes[node];
    if (!target.module || target.controllers[controller] == 0) {
        return std::nullopt;
    }
    const auto index = static_cast<std::uint16_t>(target.controllers[controller] - 1);
    return modules::Event{
        .type = modules::EventType::controller,
        .controller = index,
        .value = target.module->controllers()[index].from_automation(value),
        .automation = std::clamp(value, 0, modules::automation_max),
    };
}

std::int32_t Engine::automation_for(std::uint32_t node, std::uint8_t controller,
                                    std::int32_t value) const noexcept {
    const auto& target = song_->nodes[node];
    if (!target.module || target.controllers[controller] == 0) {
        return std::clamp(value, 0, modules::automation_max);
    }
    const auto& module = *target.module;
    const auto& info =
        module.controllers()[static_cast<std::size_t>(target.controllers[controller]) - 1];
    return modules::to_automation(
        info.in_unit([&](std::size_t index) { return module.controller(index); }), value);
}

void Engine::bind_midi(std::size_t module, std::uint8_t message, std::uint8_t controller) noexcept {
    if (module < song_->midi.size()) {
        song_->midi[module].bind(message, controller);
    }
}

void Engine::send_midi(std::uint32_t node, const modules::Event& event) noexcept {
    const auto slot = song_->plan.nodes()[node].slot;
    auto& settings = song_->midi[slot];
    if (midi_.active(settings)) {
        midi_.handle(slot, settings, event, offset_ + event.offset, song_->nodes[node].muted);
    }
}

void Engine::send_midi_control(std::uint32_t node, std::uint8_t controller, std::int32_t value,
                               std::uint32_t offset) noexcept {
    auto& settings = song_->midi[song_->plan.nodes()[node].slot];
    if (controller >= ModuleMidi::first_controller && midi_.active(settings) &&
        !song_->nodes[node].muted) {
        midi_.control(settings, controller, value, offset_ + offset,
                      song_->sequencer.short_midi_controllers());
    }
}

void Engine::pass_on(std::uint32_t number, const modules::Event& event) noexcept {
    send_midi(number, event);
    const bool ends_note = event.type == modules::EventType::note_off;
    // The last quarter is for events that end notes, so that none hangs.
    if (sent_.size() >= (ends_note ? max_sent_ : max_sent_ - max_sent_ / 4)) {
        return;
    }
    const auto index = static_cast<std::uint32_t>(sent_.size());
    sent_.push_back({event, no_event});
    auto& node = song_->nodes[number];
    if (node.first_sent == no_event) {
        node.first_sent = index;
    } else {
        sent_[node.last_sent].next = index;
    }
    node.last_sent = index;
}

std::span<const modules::Event> Engine::collect_events(Node& node) noexcept {
    const auto queued = std::span(sorted_events_).subspan(node.first_event, node.event_count);
    if (node.first_sent == no_event) {
        return queued;
    }
    sent_order_.clear();
    for (auto i = node.first_sent; i != no_event; i = sent_[i].next) {
        sent_order_.push_back(i);
    }
    std::ranges::sort(sent_order_, [this](std::uint32_t a, std::uint32_t b) {
        const auto first = sent_[a].event.offset;
        const auto second = sent_[b].event.offset;
        return first != second ? first < second : a < b;
    });
    auto end = all_events_.begin();
    auto next = queued.begin();
    for (const auto i : sent_order_) {
        const auto& event = sent_[i].event;
        for (; next != queued.end() && next->offset <= event.offset; ++next) {
            *end++ = *next;
        }
        *end++ = event;
    }
    end = std::copy(next, queued.end(), end);
    return {all_events_.begin(), end};
}

void Engine::change_flags(std::size_t module, std::uint32_t set, std::uint32_t reset) noexcept {
    if (module >= song_->flags.size()) {
        return;
    }
    song_->flags[module] = (song_->flags[module] | set) & ~reset;
    flags_changed_ = true; // process() does the rest once, however many changes there are.
}

void Engine::queue(std::uint32_t node, const modules::Event& event) noexcept {
    send_midi(node, event);
    if (queue_.size() == max_queued_) {
        process(0); // Deliver what there is, to make room.
    }
    queue_.push_back({node, event});
    ++song_->nodes[node].event_count;
}

} // namespace tracker::engine
