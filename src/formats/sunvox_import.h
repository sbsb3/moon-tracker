#pragma once

#include "core/project.h"
#include "formats/import_result.h"
#include "formats/project_check.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace tracker::formats {

/// Contents of a `.sunsynth` file.
struct SunvoxModuleFile {
    std::uint32_t version = 0;
    core::Module module;
};

enum class SunvoxFileType { unrecognised, project, module };

/// Limits on hostile files. Real songs stay far below them.
struct SunvoxLimits {
    static constexpr std::size_t slots = 65536; ///< Patterns, and separately modules.
    static constexpr std::uint32_t tracks = 1024;
    static constexpr std::uint32_t lines = 1U << 20U;
};

[[nodiscard]] SunvoxFileType detect_sunvox_file(std::span<const std::byte> file) noexcept;

/// Reads a `.sunvox` song. A damaged file yields whatever could be read, with issues. `levels` is
/// how deep songs inside it are checked.
[[nodiscard]] ImportResult<core::Project> import_sunvox(std::span<const std::byte> file,
                                                        std::uint32_t levels = check_all_songs);

/// Reads a `.sunsynth` module.
[[nodiscard]] ImportResult<SunvoxModuleFile> import_sunsynth(std::span<const std::byte> file);

} // namespace tracker::formats
