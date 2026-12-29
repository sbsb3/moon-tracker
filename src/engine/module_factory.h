#pragma once

#include "core/project.h"
#include "modules/module.h"
#include "modules/registry.h"

#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

/// All types of modules: those in the registry of `modules`, and those that contain an engine.
namespace tracker::engine {

/// Creates the module for a SunVox type name. Null if there is none yet.
[[nodiscard]] std::unique_ptr<modules::Module> create_module(std::string_view type);

/// The type names that create_module() knows, in alphabetical order.
[[nodiscard]] std::span<const std::string_view> module_types();

using modules::stored_value;

} // namespace tracker::engine
