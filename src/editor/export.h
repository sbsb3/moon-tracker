#pragma once

#include "core/project.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace tracker::editor {

struct ExportSettings {
    std::uint32_t sample_rate = 44100;
    double tail_seconds = 2.0; ///< Sound after the last line.
    /// Write a file for each module that is linked to the output, instead of one for the song.
    /// Together they sound like the song.
    bool split = false;
};

struct ExportFile {
    std::filesystem::path path;
    std::size_t module = 0; ///< Slot. 0 for the whole song.

    bool operator==(const ExportFile&) const = default;
};

/// What an export writes. The files of modules lie beside the given one, which isn't among them:
/// "song 02 Kicker.wav" for "song.wav". The number is the module's, in hexadecimal.
[[nodiscard]] std::vector<ExportFile> export_files(const core::Project& project,
                                                   const std::filesystem::path& path, bool split);

/// Renders a song to WAV files on a thread of its own. They appear only when they are complete.
///
/// The user has agreed to replace the file that they chose, but not those of modules. So nothing is
/// written if one of these exists.
class Export {
public:
    Export(std::shared_ptr<const core::Project> project, const std::filesystem::path& path,
           const ExportSettings& settings);
    /// Cancels an export that is still running.
    ~Export();
    Export(const Export&) = delete;
    Export& operator=(const Export&) = delete;

    void cancel() noexcept { cancelled_ = true; }
    /// From 0 to 1.
    [[nodiscard]] float progress() const noexcept { return progress_; }
    [[nodiscard]] bool finished() const noexcept { return finished_; }
    /// After it finished: an error, or nothing.
    [[nodiscard]] const std::string& error() const noexcept { return error_; }
    [[nodiscard]] const std::vector<ExportFile>& files() const noexcept { return files_; }

private:
    void run(const std::shared_ptr<const core::Project>& project, const ExportSettings& settings);
    [[nodiscard]] std::string write(const std::shared_ptr<const core::Project>& project,
                                    const ExportSettings& settings);
    [[nodiscard]] std::string render(const std::shared_ptr<const core::Project>& project,
                                     const ExportSettings& settings);

    std::vector<ExportFile> files_; ///< Never changes.
    std::string error_;             ///< Belongs to the thread until `finished_` is set.
    std::atomic<bool> cancelled_{false};
    std::atomic<float> progress_{0.0F};
    std::atomic<bool> finished_{false};
    std::thread thread_;
};

} // namespace tracker::editor
