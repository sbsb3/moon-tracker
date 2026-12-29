#pragma once

#include "core/project.h"
#include "modules/module.h"

#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace tracker::editor {

struct ModuleType {
    const modules::Descriptor* descriptor = nullptr;
    std::span<const modules::ControllerInfo> controllers;
    /// Owns them, if they belong to a single module.
    std::shared_ptr<const modules::ControllerList> list;
};

/// All types that can be played, by name.
[[nodiscard]] std::span<const ModuleType> module_types();
/// Null for the output and for unknown types.
[[nodiscard]] const ModuleType* find_module_type(std::string_view sunvox_type);

/// True if the ranges of some controllers depend on others.
[[nodiscard]] bool depends_on_controllers(const ModuleType& type);

/// The type of a module that exists, with the controllers that it has because of its data, and
/// with their ranges in the units that it uses. That can take long. Nothing for the output and for
/// unknown types.
[[nodiscard]] std::optional<ModuleType> module_type_of(const core::Module& module);

/// A module of this type with its default settings.
[[nodiscard]] core::Module make_module(const ModuleType& type);
/// A controller's value as the engine plays it: the default if the project has none, or one
/// outside the range.
[[nodiscard]] std::int32_t controller_value(const core::Module& module,
                                            const modules::ControllerInfo& info);
void set_controller(core::Module& module, const ModuleType& type,
                    const modules::ControllerInfo& info, std::int32_t value);

/// Adds an output if there is none. Without it nothing could ever be heard, and none can be added
/// by hand.
void require_output(core::Project& project);
/// An output, a Generator, and an empty pattern to start with.
[[nodiscard]] core::Project make_project();

} // namespace tracker::editor
