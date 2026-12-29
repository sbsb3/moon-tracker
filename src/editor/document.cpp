#include "editor/document.h"

#include "editor/module_types.h"
#include "editor/song_import.h"
#include "formats/file_io.h"
#include "formats/json.h"
#include "formats/project_file.h"

#include <algorithm>
#include <string_view>
#include <system_error>
#include <utility>

namespace tracker::editor {

namespace {
constexpr const char* untitled = "Untitled";
}

std::string to_utf8(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

std::filesystem::path from_utf8(const std::string& text) {
    return {std::u8string(text.begin(), text.end())};
}

std::filesystem::path file_name(std::string name, const char* fallback) {
    constexpr std::size_t longest = 64; // Bytes. Systems allow 255 or so for the whole name.
    if (!formats::is_utf8(name)) {
        name.clear();
    }
    if (name.size() > longest) {
        auto end = longest;
        while (end > 0 && (static_cast<unsigned char>(name[end]) & 0xC0U) == 0x80U) {
            --end; // Not in the middle of a character.
        }
        name.resize(end);
    }
    std::ranges::replace_if(
        name,
        [](char c) {
            return static_cast<unsigned char>(c) < 0x20 ||
                   std::string_view("<>:\"/\\|?*.").find(c) != std::string_view::npos;
        },
        '_');
    return from_utf8(name.empty() ? fallback : name);
}

std::filesystem::path beside(const std::filesystem::path& path, const char* what) {
    auto name = path.stem();
    name += ".";
    name += what;
    name += path.extension();
    return path.parent_path() / name;
}

std::string keep_previous(const std::filesystem::path& path) {
    std::error_code error;
    if (!std::filesystem::exists(path, error)) {
        return error ? error.message() : std::string();
    }
    const auto file = formats::read_file(path);
    return file.error.empty() ? formats::replace_file(beside(path, "previous"), file.bytes)
                              : file.error;
}

Document::Document() : history_(make_project()), title_(untitled), saved_(history_.version()) {}

void Document::replace(core::Project project, std::filesystem::path path, std::string title,
                       bool saved) {
    history_ = core::History(std::move(project));
    path_ = std::move(path);
    title_ = std::move(title);
    saved_ = saved ? std::optional(history_.version()) : std::nullopt;
}

void Document::reset() { replace(make_project(), {}, untitled, true); }

Document::OpenResult Document::open(const std::filesystem::path& path) {
    const auto file = formats::read_file(path);
    if (!file.error.empty()) {
        return {file.error, {}};
    }
    auto song = read_any_song(file.bytes);
    if (!song.value) {
        return {song.error, std::move(song.issues)};
    }
    require_output(*song.value);
    const bool own = formats::is_project_file(file.bytes);
    replace(std::move(*song.value), own ? path : std::filesystem::path(),
            to_utf8(own ? path.filename() : path.stem()), true);
    return {{}, std::move(song.issues)};
}

Document::OpenResult Document::recover(const std::filesystem::path& path) {
    auto result = open(path);
    if (result.error.empty()) {
        path_.clear();
        title_ = "Recovered song";
        saved_.reset();
    }
    return result;
}

Document::OpenResult Document::start_from(const std::filesystem::path& path) {
    auto result = open(path);
    if (result.error.empty()) {
        path_.clear();
        title_ = untitled;
    }
    return result;
}

std::string Document::save_copy(const std::filesystem::path& path) const {
    const auto written = formats::write_project(project());
    return written.error.empty() ? formats::replace_file(path, written.bytes) : written.error;
}

std::string Document::save(const std::filesystem::path& path) {
    if (auto error = save_copy(path); !error.empty()) {
        return error;
    }
    path_ = path;
    title_ = to_utf8(path.filename());
    saved_ = history_.version();
    history_.end_merge();
    return {};
}

} // namespace tracker::editor
