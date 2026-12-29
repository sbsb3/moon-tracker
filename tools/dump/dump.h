#pragma once

#include "core/project.h"
#include "formats/sunvox_import.h"

#include <string>
#include <vector>

namespace tracker::dump {

/// Text descriptions of imported files. Text from the file is made printable.
[[nodiscard]] std::string describe(const core::Project& project, bool with_events);
[[nodiscard]] std::string describe(const formats::SunvoxModuleFile& file);
[[nodiscard]] std::string describe(const std::vector<formats::ImportIssue>& issues);

} // namespace tracker::dump
