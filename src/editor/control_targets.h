#pragma once

#include "core/project.h"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

/// What a MultiCtl changes in each module that it is linked to.
namespace tracker::editor {

inline constexpr std::string_view multictl_type = "MultiCtl";

struct ControlTarget {
    std::uint32_t port = 0; ///< See core::OutputLink.
    std::int32_t min = 0;   ///< From 0 to 0x8000, as in patterns. Can be above `max`.
    std::int32_t max = 0x8000;
    std::int32_t controller = 0; ///< By its SunVox number. 0 is none.

    bool operator==(const ControlTarget&) const = default;
};

/// Always 16. A port can have several targets, one after the other.
[[nodiscard]] std::vector<ControlTarget> read_targets(const core::Module& module);
/// Changes one of them, except for its port.
bool write_target(core::Module& module, std::size_t number, const ControlTarget& target);

} // namespace tracker::editor
