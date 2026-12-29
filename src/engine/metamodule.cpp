// Written from the description in the SunVox manual, and compared with SunVox 2.1.4d. The
// controllers' numbers, ranges and defaults, and the layout of the data, are those that Radiant
// Voices documents. docs/metamodule.md lists the differences and guesses.

#include "engine/metamodule.h"

#include "engine/engine.h"
#include "engine/module_factory.h"
#include "formats/project_file.h"
#include "modules/basic_module.h"
#include "modules/event_tools.h"

#include <algorithm>
#include <format>
#include <map>
#include <utility>

namespace tracker::engine {

namespace {

namespace meta = core::metamodule;
using modules::ControllerInfo;
using modules::ControllerList;
using modules::Event;
using modules::EventType;
using modules::Scaling;
using modules::Scope;

constexpr std::string_view release_pattern = "RL";

constexpr std::array<ControllerInfo, meta::fixed_controllers> fixed{{
    {"volume", "Volume", "", 0, 1024, 256, Scaling::level, Scope::module, 1},
    {"input_module", "Input module", "", 1, 256, 1, Scaling::numeric, Scope::module, 2},
    {"play_patterns", "Play patterns", "off/repeat/once/repeat, endless/once, endless", 0, 4, 0,
     Scaling::numeric, Scope::module, 3},
    {"bpm", "BPM", "", 1, 1000, 125, Scaling::numeric, Scope::module, 4},
    {"ticks_per_line", "Ticks per line", "", 1, 31, 6, Scaling::numeric, Scope::module, 5},
}};

constexpr auto on_off(std::string_view id, std::string_view name, std::uint8_t number,
                      std::uint8_t byte, std::uint8_t bit) {
    return ControllerInfo{id,
                          name,
                          "off/on",
                          0,
                          1,
                          0,
                          Scaling::numeric,
                          Scope::module,
                          number,
                          false,
                          0,
                          {meta::options_block, byte, bit, 1}};
}

/// In the order of MetaModule::Option.
constexpr std::array<ControllerInfo, MetaModule::option_count> options{{
    on_off("arpeggiator", "Arpeggiator", 0x7F, 1, 0),
    on_off("apply_velocity", "Apply velocity to the song", 0x7E, 2, 0),
    // The file has 1 for off, but a pattern means on by it.
    {.id = "event_output",
     .name = "Event output",
     .unit = "on/off",
     .max = 1,
     .scaling = Scaling::numeric,
     .sunvox_number = 0x7D,
     .option = {meta::options_block, 3, 0, 1},
     .inverted = true},
    on_off("auto_tempo", "Follow the tempo outside", 0x7A, 4, 2),
    on_off("ignore_jumps", "Ignore jumps after the last note", 0x79, 4, 3),
    on_off("jump_to_release", "Jump to pattern RL after the last note", 0x78, 4, 4),
}};

std::shared_ptr<ControllerList> start_list() {
    auto list = std::make_shared<ControllerList>();
    list->infos.assign(fixed.begin(), fixed.end());
    return list;
}

/// Names can start with "@" and a digit for a color.
std::string read_name(std::span<const std::byte> bytes) {
    std::string name;
    for (const auto byte : bytes) {
        const auto c = static_cast<char>(std::to_integer<unsigned char>(byte));
        if (c == '\0') {
            break;
        }
        name.push_back(c);
    }
    constexpr std::string_view digits = "0123456789abcdefABCDEF";
    if (name.size() > 1 && name[0] == '@' && digits.find(name[1]) != std::string_view::npos) {
        name.erase(0, 2);
    }
    return name;
}

} // namespace

class MetaModule::Finder {
public:
    Finder(core::Project& song, std::uint32_t outer_modules)
        : song_(&song), outer_modules_(outer_modules) {}

    /// Null if the module doesn't have it. Makes sure that the song has a value for it.
    const ControllerInfo* find(std::uint32_t module, std::uint8_t number) {
        if (module == 0 || !song_->has_module(module)) {
            return nullptr;
        }
        auto& source = *song_->modules[module];
        auto& instance = instances_[module];
        if (!instance) {
            instance = create_module(source.type);
            if (!instance) {
                return nullptr;
            }
            if (auto* const inner = dynamic_cast<MetaModule*>(instance.get())) {
                inner->outer_modules_ = outer_modules_ + 1;
            }
            if (instance->descriptor().controllers_from_data) {
                std::vector<modules::DataBlock> blocks;
                for (const auto& data : source.data) {
                    blocks.push_back({data.index, data.bytes});
                }
                std::vector<std::string> ignored; // The inner engine reports them.
                instance->load_data(blocks, ignored);
            }
        }
        const auto of_number = [&](std::size_t wanted) -> const ControllerInfo* {
            const auto infos = instance->controllers();
            const auto info = std::ranges::find_if(infos, [&](const ControllerInfo& candidate) {
                return candidate.sunvox_number == wanted && candidate.option.count == 0;
            });
            return info == infos.end() ? nullptr : &*info;
        };
        const auto* const info = of_number(number);
        while (info != nullptr && source.controllers.size() < number) {
            const auto* const missing = of_number(source.controllers.size() + 1);
            source.controllers.push_back(missing != nullptr ? missing->initial : 0);
        }
        return info;
    }

    /// Of a module for which find() found something.
    [[nodiscard]] std::span<const ControllerInfo> controllers(std::uint32_t module) const {
        return instances_.at(module)->controllers();
    }

private:
    core::Project* song_;
    std::uint32_t outer_modules_;
    std::map<std::uint32_t, std::unique_ptr<modules::Module>> instances_;
};

class MetaModule::NoteEnds final : public modules::EventOutput {
public:
    explicit NoteEnds(modules::EventOutput& output) : output_(&output) {}

    [[nodiscard]] std::size_t port_count() const noexcept override { return output_->port_count(); }
    [[nodiscard]] std::uint32_t port(std::size_t index) const noexcept override {
        return output_->port(index);
    }
    [[nodiscard]] bool has_controller(std::uint32_t port) const noexcept override {
        return output_->has_controller(port);
    }
    void send(std::uint32_t port, const Event& event) noexcept override {
        if (event.type == EventType::note_off || event.type == EventType::all_notes_off) {
            output_->send(port, event);
        }
    }
    void automate(std::uint32_t /*port*/, std::uint8_t /*controller*/, std::int32_t /*value*/,
                  std::uint32_t /*offset*/) noexcept override {}
    void set_hertz(std::uint32_t /*port*/, std::uint8_t /*controller*/, std::int32_t /*hertz*/,
                   std::int32_t /*lowest*/, std::int32_t /*highest*/,
                   std::uint32_t /*offset*/) noexcept override {}

private:
    modules::EventOutput* output_;
};

MetaModule::MetaModule() {
    static const std::shared_ptr<const ControllerList> without_song = [] {
        auto list = start_list();
        list->infos.insert(list->infos.end(), options.begin(), options.end());
        return list;
    }();
    set_controllers(without_song);
}

MetaModule::~MetaModule() = default;

void MetaModule::set_controllers(std::shared_ptr<const ControllerList> list) {
    controllers_ = std::move(list);
    values_.clear();
    for (const auto& info : controllers_->infos) {
        values_.push_back(info.initial);
    }
}

void MetaModule::set_controller(std::size_t index, std::int32_t value) noexcept {
    if (index < values_.size()) {
        const auto& info = controllers_->infos[index];
        values_[index] = std::clamp(value, info.min, info.limit());
    }
}

void MetaModule::load_data(std::span<const modules::DataBlock> blocks,
                           std::vector<std::string>& issues) {
    engine_.reset(); // It uses the song.
    song_.reset();
    targets_.clear();
    release_line_.reset();
    if (const auto file = modules::find_data(blocks, meta::song_block);
        !file.empty() && outer_modules_ + 1 < meta::max_songs) {
        // The importer has reported what is wrong with it.
        auto song = formats::read_song(file, 0);
        if (song.value) {
            song_ = std::make_shared<core::Project>(std::move(*song.value));
        } else {
            issues.push_back(std::format("the song inside can't be read: {}", song.error));
        }
    }
    auto list = start_list();
    if (song_) {
        for (std::size_t slot = 0; slot < song_->patterns.size(); ++slot) {
            const auto* pattern = song_->pattern_for_slot(slot);
            const std::int64_t line = song_->patterns[slot].x;
            if (pattern != nullptr && pattern->name == release_pattern) {
                release_line_ =
                    std::max<std::int64_t>(std::min(release_line_.value_or(line), line), 0);
            }
        }
    }
    const auto count = std::min(static_cast<std::size_t>(modules::read_u8(
                                    modules::find_data(blocks, meta::options_block), 0)),
                                meta::max_user_controllers);
    const auto mapping = modules::find_data(blocks, meta::mapping_block);
    core::Project nothing;
    Finder finder(song_ ? *song_ : nothing, outer_modules_);
    for (std::size_t i = 0; i < count; ++i) {
        const auto place = i * meta::mapping_size;
        const auto module = static_cast<std::uint32_t>(modules::read_u16(mapping, place));
        const auto number = modules::read_u16(mapping, place + 2) + 1; // Counted from 0 there.
        const auto* const found =
            number <= 255 ? finder.find(module, static_cast<std::uint8_t>(number)) : nullptr;
        ControllerInfo info;
        info.max = modules::automation_max;
        targets_.push_back({});
        if (found != nullptr) {
            info = *found;
            if (!info.unit_maxima.empty()) {
                // The unit is a controller of the module inside, so it can't be followed here.
                const auto infos = finder.controllers(module);
                info = info.in_unit([&](std::size_t index) {
                    return stored_value(*song_->modules[module], infos[index]);
                });
                info.unit_maxima = {};
            }
            info.scope = Scope::module;
            // A file that leaves the value out means what its song has.
            if (const auto value =
                    song_->modules[module]->controllers[static_cast<std::size_t>(number) - 1];
                info.contains(value)) {
                info.initial = value;
            }
            targets_.back() = {module, static_cast<std::uint8_t>(number)};
        }
        auto name = read_name(
            modules::find_data(blocks, meta::first_name_block + static_cast<std::uint32_t>(i)));
        if (name.empty()) {
            name = found != nullptr ? std::string(found->name) : std::format("User {}", i + 1);
        }
        info.name = list->texts.emplace_back(std::move(name));
        info.id = list->texts.emplace_back(std::format("user_{}", i + 1));
        info.sunvox_number = static_cast<std::uint8_t>(list->infos.size() + 1);
        list->infos.push_back(info);
    }
    list->infos.insert(list->infos.end(), options.begin(), options.end());
    set_controllers(std::move(list));
}

void MetaModule::prepare(const modules::PrepareInfo& info) {
    engine_.reset();
    issues_.clear();
    held_count_ = 0;
    if (!song_) {
        return;
    }
    if (info.songs >= meta::max_songs) {
        issues_.emplace_back("too many songs are inside each other");
        return;
    }
    song_->bpm = values_[bpm];
    song_->ticks_per_line = values_[ticks_per_line];
    song_->global_volume = static_cast<std::uint32_t>(values_[volume]);
    for (std::size_t i = 0; i < targets_.size(); ++i) {
        if (const auto& target = targets_[i]; target.module != 0) {
            song_->modules[target.module]->controllers[target.controller - 1U] =
                values_[meta::fixed_controllers + i];
        }
    }
    engine_ = std::make_unique<Engine>(song_, EngineConfig{
                                                  .sample_rate = info.sample_rate,
                                                  .smoothing = info.smoothing_frames != 0,
                                                  .seed = static_cast<std::uint32_t>(info.seed),
                                                  .noise = info.noise,
                                                  .songs = info.songs + 1,
                                                  .inside_effect = info.inside_effect,
                                              });
    engine_->set_input_module(static_cast<std::size_t>(values_[input_module]));
    engine_->sequencer().set_output_playable(option(event_output) == 0);
    update_loop();
    issues_ = engine_->issues();
}

unsigned MetaModule::process(const modules::ProcessArgs& args) noexcept {
    if (!engine_) {
        for (const auto& event : args.events) {
            if (event.type == EventType::controller) {
                set_controller(event.controller, event.value);
            }
        }
        return 0;
    }
    std::optional<NoteEnds> note_ends;
    if (args.event_output != nullptr) {
        note_ends.emplace(*args.event_output);
    }
    const auto surround = [&](std::uint32_t offset) {
        engine_->surround(
            {.inputs = args.inputs,
             .events = option(event_output) == 0 || !note_ends ? args.event_output : &*note_ends},
            offset);
        if (option(auto_tempo) != 0) {
            engine_->follow(args.timing);
        }
    };
    modules::for_each_segment(
        args,
        [&](const Event& event) {
            surround(event.offset);
            handle(event);
        },
        [&](const modules::Segment& segment) {
            surround(segment.offset);
            engine_->render({segment.outputs[0], segment.frames},
                            {segment.outputs[1], segment.frames});
        });
    engine_->surround({}, 0);
    return 2;
}

void MetaModule::handle(const Event& event) noexcept {
    switch (event.type) {
    case EventType::controller:
        set_controller(event.controller, event.value);
        change(event.controller, event.automation);
        return;
    case EventType::note_on:
        begin_note(event);
        break;
    case EventType::note_off:
        end_note(event.note);
        break;
    case EventType::pitch:
        set_pitch(event.value);
        break;
    case EventType::velocity:
        set_velocity(event.velocity);
        break;
    case EventType::all_notes_off:
        held_count_ = 0;
        engine_->stop(); // In the endless modes too.
        if (values_[play_patterns] == off) {
            // All modules get it, as if they were outside. Some effects forget their sound then.
            engine_->end_all_notes();
            return;
        }
        break;
    case EventType::stop:
        held_count_ = 0;
        engine_->stop();
        engine_->silence();
        return;
    case EventType::sample_offset:
        go_to(event.value / 256);
        break;
    case EventType::relative_offset: {
        const auto lines = std::max<std::int64_t>(engine_->sequencer().song_lines(), 1);
        go_to(lines * event.value / modules::automation_max % lines);
        break;
    }
    default:
        break;
    }
    engine_->receive(event);
}

void MetaModule::change(std::size_t index, std::int32_t automation) noexcept {
    if (index >= values_.size()) {
        return;
    }
    const auto value = values_[index];
    if (index >= meta::fixed_controllers) {
        const auto user = index - meta::fixed_controllers;
        if (user < targets_.size()) {
            if (const auto& target = targets_[user]; target.module != 0) {
                engine_->control(target.module, target.controller, value, automation);
            }
        } else if (user == targets_.size() + event_output) {
            engine_->sequencer().set_output_playable(value == 0);
        } else if (user == targets_.size() + auto_tempo) {
            engine_->follow_again();
        }
        return; // The other options are read when they are needed.
    }
    switch (index) {
    case volume:
        engine_->set_volume(value, false);
        break;
    case input_module:
        engine_->set_input_module(static_cast<std::size_t>(value));
        break;
    case play_patterns:
        if (value == off || (value < endless_repeat && held_count_ == 0)) {
            engine_->stop();
        }
        update_loop();
        break;
    case bpm:
        engine_->set_bpm(value);
        break;
    default:
        engine_->sequencer().change_ticks_per_line(value);
        break;
    }
}

void MetaModule::begin_note(const Event& event) noexcept {
    if (held_count_ == held_.size()) {
        std::shift_left(held_.begin(), held_.end(), 1);
        --held_count_;
    }
    held_[held_count_++] = event.note;
    set_pitch(event.value);
    set_velocity(event.velocity);
    if (values_[play_patterns] != off) {
        engine_->restart();
    }
}

void MetaModule::go_to(std::int64_t line) noexcept {
    const auto mode = values_[play_patterns];
    if (mode == off) {
        return;
    }
    if (line >= 0 && line < engine_->sequencer().song_lines()) {
        engine_->restart(line);
    } else if (mode == repeat || mode == endless_repeat) {
        engine_->restart(engine_->sequencer().restart_line());
    } else {
        engine_->stop();
    }
}

void MetaModule::end_note(modules::NoteId note) noexcept {
    const auto end = held_.begin() + static_cast<std::ptrdiff_t>(held_count_);
    const auto kept = std::remove(held_.begin(), end, note);
    if (kept != end) {
        held_count_ = static_cast<std::size_t>(kept - held_.begin());
        if (held_count_ == 0) {
            after_last_note();
        }
    }
}

void MetaModule::after_last_note() noexcept {
    if (values_[play_patterns] < endless_repeat) {
        engine_->stop();
        return;
    }
    if (option(ignore_jumps) != 0) {
        engine_->sequencer().ignore_jumps();
    }
    if (option(jump_to_release) != 0 && release_line_) {
        engine_->jump_now(*release_line_);
    }
}

void MetaModule::set_pitch(std::int32_t pitch) noexcept {
    engine_->set_transposition(option(arpeggiator) != 0 ? modules::note_of(pitch) - modules::c5
                                                        : 0);
}

void MetaModule::set_velocity(std::int32_t velocity) noexcept {
    engine_->set_velocity_scale(option(apply_velocity) != 0 ? velocity : modules::max_velocity);
}

void MetaModule::update_loop() noexcept {
    const auto mode = values_[play_patterns];
    engine_->set_loop(mode == repeat || mode == endless_repeat);
}

} // namespace tracker::engine
