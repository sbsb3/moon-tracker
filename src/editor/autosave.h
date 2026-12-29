#pragma once

#include "core/project.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace tracker::editor {

/// Keeps a copy of unsaved changes in a folder, so that they survive a crash. Every session has a
/// file of its own, which disappears when the session ends properly.
class Autosave {
public:
    using Clock = std::chrono::steady_clock;

    explicit Autosave(std::filesystem::path folder,
                      std::chrono::seconds interval = std::chrono::seconds(60));
    /// Waits for a copy that is being written. Leaves the file, if there is one.
    ~Autosave();
    Autosave(const Autosave&) = delete;
    Autosave& operator=(const Autosave&) = delete;

    /// 0 for no more copies.
    void set_interval(std::chrono::seconds interval) noexcept {
        enabled_ = interval.count() > 0;
        interval_ = interval;
    }

    /// Copies left by sessions that crashed or are still running, the newest first.
    [[nodiscard]] std::vector<std::filesystem::path> leftovers() const;

    /// Call it regularly. Writes a copy on another thread if this version wasn't copied yet and
    /// the last copy is old enough. Returns an error of an earlier copy, once.
    std::string update(const std::shared_ptr<const core::Project>& project, std::uint64_t version,
                       bool modified, Clock::time_point now = Clock::now());
    /// Removes the copy, because the changes are saved or given up. Also when a song was replaced:
    /// versions of different songs have the same numbers.
    void discard();

    [[nodiscard]] const std::filesystem::path& file() const noexcept { return file_; }

private:
    std::string finish();

    std::filesystem::path folder_;
    std::filesystem::path file_;
    std::chrono::seconds interval_;
    bool enabled_ = true;
    std::optional<std::uint64_t> copied_;
    std::optional<Clock::time_point> last_;
    std::future<std::string> writing_;
};

} // namespace tracker::editor
