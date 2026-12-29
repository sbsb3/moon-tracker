#pragma once

#include "core/metamodule.h"
#include "core/project.h"
#include "modules/module.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace tracker::engine {

class Engine;

/// Plays a whole song inside a single module. docs/metamodule.md describes it.
class MetaModule final : public modules::Module {
public:
    static constexpr modules::Descriptor static_descriptor{
        .id = "metamodule",
        .name = "MetaModule",
        .sunvox_type = core::metamodule::type,
        .version = 1,
        .category = modules::Category::misc,
        .audio_inputs = 2,
        .audio_outputs = 2,
        .accepts_notes = true,
        .sends_events = true,
        .sends_notes = true,
        .sends_values = true,
        .controllers_from_data = true,
    };

    /// The controllers that users define follow, and then the options.
    enum Controller : std::uint8_t { volume, input_module, play_patterns, bpm, ticks_per_line };
    enum Option : std::uint8_t {
        arpeggiator,
        apply_velocity,
        event_output, ///< 0 is on. In patterns, 1 is.
        auto_tempo,
        ignore_jumps,
        jump_to_release,
        option_count
    };
    enum PlayMode : std::uint8_t { off, repeat, once, endless_repeat, endless_once };

    MetaModule();
    ~MetaModule() override;

    [[nodiscard]] const modules::Descriptor& descriptor() const noexcept override {
        return static_descriptor;
    }
    [[nodiscard]] std::span<const modules::ControllerInfo> controllers() const noexcept override {
        return controllers_->infos;
    }
    [[nodiscard]] std::shared_ptr<const modules::ControllerList>
    shared_controllers() const override {
        return controllers_;
    }
    [[nodiscard]] std::int32_t controller(std::size_t index) const noexcept override {
        return index < values_.size() ? values_[index] : 0;
    }
    void set_controller(std::size_t index, std::int32_t value) noexcept override;
    void load_data(std::span<const modules::DataBlock> blocks,
                   std::vector<std::string>& issues) override;
    void prepare(const modules::PrepareInfo& info) override;
    [[nodiscard]] std::vector<std::string> issues() const override { return issues_; }
    [[nodiscard]] unsigned process(const modules::ProcessArgs& args) noexcept override;

private:
    /// What a controller that a user has defined changes.
    struct Target {
        std::uint32_t module = 0; ///< 0 for none.
        std::uint8_t controller = 0;
    };

    /// Finds the controllers of modules in the song. Slow ones are kept.
    class Finder;

    /// Without the event output, only the ends of notes still leave, so that none hangs.
    class NoteEnds;

    static constexpr std::size_t max_held_notes = 128;

    void set_controllers(std::shared_ptr<const modules::ControllerList> list);
    [[nodiscard]] std::int32_t option(Option number) const noexcept {
        return values_[core::metamodule::fixed_controllers + targets_.size() + number];
    }
    void handle(const modules::Event& event) noexcept;
    void change(std::size_t index, std::int32_t automation) noexcept;
    void begin_note(const modules::Event& event) noexcept;
    /// What effects 07 and 09 do.
    void go_to(std::int64_t line) noexcept;
    void end_note(modules::NoteId note) noexcept;
    void after_last_note() noexcept;
    void set_pitch(std::int32_t pitch) noexcept;
    void set_velocity(std::int32_t velocity) noexcept;
    void update_loop() noexcept;

    std::uint32_t outer_modules_ = 0; ///< MetaModules around this one while controllers are found.
    std::shared_ptr<const modules::ControllerList> controllers_;
    std::vector<std::int32_t> values_;
    std::vector<Target> targets_;
    std::shared_ptr<core::Project> song_; ///< The engine reads it, so only prepare() changes it.
    std::vector<std::string> issues_;
    std::optional<std::int64_t> release_line_; ///< Where the pattern "RL" begins.
    std::unique_ptr<Engine> engine_;
    std::array<modules::NoteId, max_held_notes> held_{}; ///< The oldest one first.
    std::size_t held_count_ = 0;
};

} // namespace tracker::engine
