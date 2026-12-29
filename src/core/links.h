#pragma once

#include "core/project.h"

#include <cstddef>
#include <cstdint>
#include <vector>

/// The links between modules, seen from the modules that they come from. MultiCtl and MultiSynth
/// treat each of their outputs differently, so every link has a port: its place there.
namespace tracker::core {

struct OutputLink {
    std::uint32_t from = 0;
    std::uint32_t to = 0;
    std::uint32_t port = 0;
    std::size_t input = 0;   ///< Index in the inputs of `to`.
    std::int32_t target = 0; ///< See link_target().

    bool operator==(const OutputLink&) const = default;
};

/// Ports beyond this are treated as missing.
inline constexpr std::int32_t max_port = 65535;

/// Controllers have numbers from 1 to this.
inline constexpr std::int32_t max_target = 255;

/// The controller that a link leads to, by its SunVox number. Only values travel there, neither
/// sound nor notes. 0 is the whole module. A file can hold any number: such a link does nothing.
[[nodiscard]] std::int32_t link_target(const Module& to, std::size_t input) noexcept;
[[nodiscard]] constexpr bool valid_target(std::int32_t target) noexcept {
    return target >= 0 && target <= max_target;
}

/// All links between modules that exist, sorted by source and port. No two links of a source share
/// a port: those that a project leaves out, or claims twice, get the first free one.
[[nodiscard]] std::vector<OutputLink> output_links(const Project& project);

/// Whether sound takes a while from one module to the other, so that the link may close a loop.
/// That is so between two Feedback modules, unless the link leads to a controller.
[[nodiscard]] bool delays_sound(const Module& from, const Module& to);

/// Whether a module only hands its sound to the next Feedback module: it is one, and gets nothing
/// from another.
[[nodiscard]] bool starts_delay(const Project& project, std::size_t slot);

/// Writes the ports of all links of one module into the project, so that they stay as they are
/// when other links come or go.
void fix_ports(Project& project, std::size_t from);

} // namespace tracker::core
