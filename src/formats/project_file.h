#pragma once

#include "core/project.h"
#include "formats/import_result.h"
#include "formats/project_check.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace tracker::formats {

/// The version of the project format that is written. docs/project-format.md describes it and says
/// when it has to change.
inline constexpr std::int64_t project_format_version = 1;

/// Limits on hostile files. Slots, tracks and lines are limited as in SunVox files.
struct ProjectLimits {
    static constexpr std::uint64_t events = std::uint64_t{1} << 25U; ///< Cells of all patterns.
    static constexpr std::size_t json_size = std::size_t{1} << 28U;
};

/// Whether the file looks like a project in our own format.
[[nodiscard]] bool is_project_file(std::span<const std::byte> file) noexcept;

/// Reads a project in our own format. A damaged file yields whatever could be read, with issues.
/// `levels` is how deep songs inside it are checked.
[[nodiscard]] ImportResult<core::Project> read_project(std::span<const std::byte> file,
                                                       std::uint32_t levels = check_all_songs);

/// Reads a song in our own format or SunVox's.
[[nodiscard]] ImportResult<core::Project> read_song(std::span<const std::byte> file,
                                                    std::uint32_t levels = check_all_songs);

struct WrittenProject {
    std::vector<std::byte> bytes;
    std::string error; ///< Not empty if the project can't be saved without loss.
};

/// Writes a project in our own format, and reads it back to be sure that nothing was lost.
[[nodiscard]] WrittenProject write_project(const core::Project& project);

/// Reads a single module, from a file of our own or from a `.sunsynth` file. It has no links.
[[nodiscard]] ImportResult<core::Module> read_module(std::span<const std::byte> file,
                                                     std::uint32_t levels = check_all_songs);

/// Writes a module without its links as a file of its own, and reads it back in the same way.
[[nodiscard]] WrittenProject write_module(core::Module module);

} // namespace tracker::formats
