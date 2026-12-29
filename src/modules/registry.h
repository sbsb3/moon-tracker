#pragma once

#include "core/project.h"
#include "modules/module.h"

#include <memory>
#include <span>
#include <string_view>

namespace tracker::modules {

/// Creates the module for a SunVox type name. Null if there is none yet.
[[nodiscard]] std::unique_ptr<Module> create_from_sunvox_type(std::string_view type);

/// The type names that create_from_sunvox_type() knows, in alphabetical order.
[[nodiscard]] std::span<const std::string_view> sunvox_types() noexcept;

/// The value of a controller or option in a project, before checking it.
[[nodiscard]] std::int32_t stored_value(const core::Module& module, const ControllerInfo& info);

} // namespace tracker::modules
