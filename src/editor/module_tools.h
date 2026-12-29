#pragma once

#include "core/pattern_edit.h"
#include "core/project.h"
#include "editor/module_types.h"
#include "engine/midi_player.h"
#include "modules/module.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

/// What the interface does with modules and their controllers, without drawing.
namespace tracker::editor {

/// Whether it is shown among a module's controllers. Those that choose and change one harmonic of a
/// SpectraVoice aren't: the harmonics have a table of their own.
[[nodiscard]] bool is_listed(const modules::ControllerInfo& info);

/// The smallest value in a pattern that sets the controller to `value`, or the nearest one.
[[nodiscard]] std::uint16_t pattern_value(const modules::ControllerInfo& info, std::int32_t value);
/// The values of all listed controllers that patterns can change.
[[nodiscard]] std::vector<core::Control> controls_of(const core::Module& module,
                                                     const ModuleType& type);
/// Gives the listed controllers random values. The volume stays, so that it doesn't get too loud,
/// and so do options and what starts a recording. False if there is nothing to change.
bool randomize(core::Module& module, const ModuleType& type, std::uint32_t seed);

/// The MIDI controller that changes a module's controller; null if there is none.
[[nodiscard]] const core::MidiControl* midi_control(const core::Module& module,
                                                    std::uint8_t controller);
/// Whether a MIDI controller can change it. Settings that patterns can't change are left out.
[[nodiscard]] bool takes_midi(const modules::ControllerInfo& info);
/// Whether a link can lead to it. Those that count only when a module begins are left out.
[[nodiscard]] bool takes_link(const modules::ControllerInfo& info);
/// Whether a module sends values, so that its links can lead to controllers.
[[nodiscard]] bool sends_values(const core::Module& module);
/// One that covers the whole range.
[[nodiscard]] core::MidiControl make_midi_control(const modules::ControllerInfo& info,
                                                  std::uint8_t channel, std::uint8_t number);
/// Replaces the one for the same controller. False if it isn't valid.
bool set_midi_control(core::Module& module, const core::MidiControl& control);
bool remove_midi_control(core::Module& module, std::uint8_t controller);
/// What MIDI does in a song. Each module says which notes it plays. The selected one hears only
/// `channel`, counted from 1, unless it always plays; 0 means all channels.
[[nodiscard]] engine::MidiMap midi_map(const core::Project& project, std::size_t selected,
                                       std::uint8_t channel = core::MidiNotes::any_channel);

/// The names of the MIDI ports that modules of a song play, each once.
[[nodiscard]] std::vector<std::string> midi_ports(const core::Project& project);

/// A number for each controller. Neighbours have the same one if they belong together, which their
/// IDs tell: "filter_type" and "filter_frequency", or several that share no beginning.
[[nodiscard]] std::vector<std::size_t>
controller_groups(std::span<const modules::ControllerInfo> controllers);

/// The next module by number, or the one before, and round again at the end. `from` if there is no
/// other.
[[nodiscard]] std::size_t neighbour_module(const core::Project& project, std::size_t from,
                                           bool forward, bool only_synths);
/// Turns off mute and solo everywhere. False if none was on.
bool unmute_all(core::Project& project);

/// Where to begin to draw a wave, so that it seems to stand still: where it rises through zero, as
/// long as `shown` points follow. Otherwise the latest ones are shown.
[[nodiscard]] std::size_t wave_start(std::span<const float> wave, std::size_t shown);

/// Whether a text contains another one. Upper and lower case are the same for A to Z.
[[nodiscard]] bool contains_text(std::string_view text, std::string_view wanted);

} // namespace tracker::editor
