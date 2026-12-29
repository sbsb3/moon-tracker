#pragma once

#include "core/pattern_edit.h"
#include "core/project.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

/// The changes that an editor makes to a project. They check their arguments, and leave the project
/// alone if they return false or nothing.
namespace tracker::core {

/// Copied modules without the output. Their inputs are places in this list, or Module::no_link.
struct ModuleClip {
    std::vector<Module> modules;
};

/// Copied patterns. Clones refer to places in this list, so it doesn't depend on the song.
struct PatternClip {
    std::vector<PatternSlot> patterns;
};

/// The pattern that a slot plays, following a clone.
[[nodiscard]] Pattern* pattern_for_slot(Project& project, std::size_t slot);
/// Uses the first empty slot. Returns its number.
std::optional<std::size_t> add_pattern(Project& project, Pattern pattern, std::int32_t x,
                                       std::int32_t y);
std::optional<std::size_t> clone_pattern(Project& project, std::size_t slot, std::int32_t x,
                                         std::int32_t y);
/// Splits a pattern before a line. The rest becomes a pattern of its own behind it, whose number is
/// returned, and clones are split likewise. Nothing if a part would be empty or there is no room.
std::optional<std::size_t> slice_pattern(Project& project, std::size_t slot, std::uint32_t line);
/// Turns a clone into a pattern of its own.
bool detach_clone(Project& project, std::size_t slot);
/// If the pattern has clones, the first one takes over its events.
bool remove_pattern(Project& project, std::size_t slot);
/// Whether slice_pattern() would change what is heard: because a note sounds on over the cut, or
/// because an effect refers to lines by their numbers.
[[nodiscard]] bool slice_is_heard(const Project& project, std::size_t slot, std::uint32_t line);
/// Changes whether patterns in the same row of the timeline share their tracks.
void set_supertracks(Project& project, bool on);
/// Changes whether notes sound on after the end of a pattern, and of its clones.
bool set_keep_notes(Project& project, std::size_t slot, bool on);

// The following take any number of slots, in any order, and ignore those with no pattern. Those
// that return slots give them in rising order of the originals; nothing if there isn't enough room.

/// Moves all by the same distance, and less if one would get too far away. False for no movement.
bool move_patterns(Project& project, std::span<const std::size_t> slots, std::int32_t x,
                   std::int32_t y);
bool remove_patterns(Project& project, std::span<const std::size_t> slots);
/// Turns all clones among them into patterns of their own.
bool detach_clones(Project& project, std::span<const std::size_t> slots);
/// Splits all that lie on both sides of a line of the song. Returns the parts behind it.
std::vector<std::size_t> slice_patterns(Project& project, std::span<const std::size_t> slots,
                                        std::int64_t line);
/// Sets or clears a flag of PatternSlot: mute or solo. False if nothing changes.
bool set_pattern_flag(Project& project, std::span<const std::size_t> slots, std::uint32_t flag,
                      bool on);
/// Clears mute and solo everywhere.
bool unmute_patterns(Project& project);
/// Clones all, moved by this distance. Mute and solo stay.
std::vector<std::size_t> clone_patterns(Project& project, std::span<const std::size_t> slots,
                                        std::int32_t x, std::int32_t y);
/// Patterns that were clones of each other stay so.
[[nodiscard]] PatternClip copy_patterns(const Project& project, std::span<const std::size_t> slots);
std::vector<std::size_t> paste_patterns(Project& project, const PatternClip& clip, std::int32_t x,
                                        std::int32_t y);

/// The pattern that plays at a line of the song: `slot` if it does, or else the nearest to it from
/// top to bottom.
[[nodiscard]] std::optional<std::size_t> pattern_at(const Project& project, std::int64_t line,
                                                    std::size_t slot);
/// The line after the last pattern.
[[nodiscard]] std::int64_t song_end(const Project& project);

/// Uses an empty slot that no pattern refers to, but never slot 0.
std::optional<std::size_t> add_module(Project& project, Module module);
/// Removes a module and the links from it. Events that refer to it stay. The output can't go.
bool remove_module(Project& project, std::size_t slot);
/// `target` is the number of the controller that a link leads to, or 0 for the whole module. Two
/// modules can have several links with different targets.
[[nodiscard]] bool connected(const Project& project, std::size_t from, std::size_t to,
                             std::int32_t target = 0);
/// False if the link exists or would close a loop without a pair of Feedback modules in it.
bool connect(Project& project, std::size_t from, std::size_t to, std::int32_t target = 0);
bool disconnect(Project& project, std::size_t from, std::size_t to, std::int32_t target = 0);

// As with patterns: any number of slots, in any order. Slots without a module are ignored.

bool move_modules(Project& project, std::span<const std::size_t> slots, std::int32_t x,
                  std::int32_t y);
/// Adds this many 256ths of the normal size to that of each module, within the limits.
bool resize_modules(Project& project, std::span<const std::size_t> slots, std::int32_t change);
/// Without a colour, modules look like others of their kind.
bool set_module_color(Project& project, std::span<const std::size_t> slots,
                      const std::optional<Color>& color);
/// False if the layer is outside of the limits.
bool set_module_layer(Project& project, std::span<const std::size_t> slots, std::int32_t layer);
/// Without a picture, modules show that of the module view.
bool set_module_picture(Project& project, std::span<const std::size_t> slots,
                        std::optional<ModulePicture> picture);
/// All but the output.
bool remove_modules(Project& project, std::span<const std::size_t> slots);
/// Removes the links between these modules and all others.
bool detach_modules(Project& project, std::span<const std::size_t> slots);
/// Keeps only the links among the modules, with their ports.
[[nodiscard]] ModuleClip copy_modules(const Project& project, std::span<const std::size_t> slots);
std::vector<std::size_t> paste_modules(Project& project, const ModuleClip& clip, std::int32_t x,
                                       std::int32_t y);
/// Copies modules with all of their links, so that the copies sound like the originals.
std::vector<std::size_t> duplicate_modules(Project& project, std::span<const std::size_t> slots,
                                           std::int32_t x, std::int32_t y);

} // namespace tracker::core
