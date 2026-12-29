#include "editor/autosave.h"

#include "formats/file_io.h"
#include "formats/project_file.h"

#include <algorithm>
#include <exception>
#include <format>
#include <random>
#include <system_error>
#include <utility>

namespace tracker::editor {

namespace {
constexpr const char* extension = ".autosave";

std::string write_copy(const std::shared_ptr<const core::Project>& project,
                       const std::filesystem::path& file) {
    try {
        std::error_code ignored; // Writing reports the problem.
        std::filesystem::create_directories(file.parent_path(), ignored);
        const auto written = formats::write_project(*project);
        return written.error.empty() ? formats::replace_file(file, written.bytes) : written.error;
    } catch (const std::exception& error) {
        return error.what();
    }
}
} // namespace

Autosave::Autosave(std::filesystem::path folder, std::chrono::seconds interval)
    : folder_(std::move(folder)), interval_(interval) {
    std::random_device random;
    file_ = folder_ / std::format("{:08x}{:08x}{}", random(), random(), extension);
}

Autosave::~Autosave() { static_cast<void>(finish()); }

std::string Autosave::finish() { return writing_.valid() ? writing_.get() : std::string(); }

std::vector<std::filesystem::path> Autosave::leftovers() const {
    std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> found;
    std::error_code error;
    for (std::filesystem::directory_iterator entry(folder_, error), end; !error && entry != end;
         entry.increment(error)) {
        if (entry->path().extension() == extension && entry->path() != file_) {
            std::error_code ignored;
            found.emplace_back(entry->last_write_time(ignored), entry->path());
        }
    }
    std::ranges::sort(found, std::greater{});
    std::vector<std::filesystem::path> result;
    for (auto& [time, path] : found) {
        result.push_back(std::move(path));
    }
    return result;
}

std::string Autosave::update(const std::shared_ptr<const core::Project>& project,
                             std::uint64_t version, bool modified, Clock::time_point now) {
    if (writing_.valid()) {
        if (writing_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            return {};
        }
        if (auto error = finish(); !error.empty()) {
            copied_.reset(); // Tried again after the interval.
            return error;
        }
    }
    if (!modified) {
        if (copied_) { // Undone or saved.
            discard();
        }
        return {};
    }
    if (!last_) {
        last_ = now; // The interval starts with the first change.
    }
    if (enabled_ && copied_ != version && now - *last_ >= interval_) {
        copied_ = version;
        last_ = now;
        writing_ = std::async(std::launch::async, write_copy, project, file_);
    }
    return {};
}

void Autosave::discard() {
    static_cast<void>(finish());
    std::error_code ignored;
    std::filesystem::remove(file_, ignored);
    copied_.reset();
    last_.reset();
}

} // namespace tracker::editor
