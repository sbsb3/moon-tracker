#pragma once

#include "core/history.h"
#include "formats/import_result.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace tracker::editor {

/// A song that is being edited, with its file and its history.
class Document {
public:
    /// A new song.
    Document();

    struct OpenResult {
        std::string error; ///< Not empty if nothing was opened. The document is unchanged then.
        std::vector<formats::ImportIssue> issues;
    };

    void reset();
    /// Opens a song in our own format, SunVox's or as a MIDI file. Songs of the latter two have no
    /// path afterwards, because they can't be saved in their own format.
    [[nodiscard]] OpenResult open(const std::filesystem::path& path);
    /// Opens an autosaved copy as an unsaved song.
    [[nodiscard]] OpenResult recover(const std::filesystem::path& path);
    /// Begins a new song with the contents of a file.
    [[nodiscard]] OpenResult start_from(const std::filesystem::path& path);
    /// Returns an error, or nothing.
    [[nodiscard]] std::string save(const std::filesystem::path& path);
    /// Writes a copy. The document keeps its own file, and stays modified if it was.
    [[nodiscard]] std::string save_copy(const std::filesystem::path& path) const;

    [[nodiscard]] core::History& history() noexcept { return history_; }
    [[nodiscard]] const core::History& history() const noexcept { return history_; }
    [[nodiscard]] const core::Project& project() const noexcept { return *history_.project(); }
    /// Empty if the song was never saved.
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }
    /// The file's name, or a stand-in, in UTF-8.
    [[nodiscard]] const std::string& title() const noexcept { return title_; }
    [[nodiscard]] bool modified() const noexcept {
        return !saved_ || *saved_ != history_.version();
    }

private:
    void replace(core::Project project, std::filesystem::path path, std::string title, bool saved);

    core::History history_;
    std::filesystem::path path_;
    std::string title_;
    std::optional<std::uint64_t> saved_; ///< The version in the file.
};

/// A name beside a song's file, such as "song.backup.tracker" for "song.tracker".
[[nodiscard]] std::filesystem::path beside(const std::filesystem::path& path, const char* what);
/// Keeps the contents of a file that is about to be replaced, as "song.previous.tracker". Returns
/// an error, or nothing; also nothing if there is no such file yet.
[[nodiscard]] std::string keep_previous(const std::filesystem::path& path);

/// Makes a file name, without an extension, of a name that can hold anything because it comes from
/// a file.
[[nodiscard]] std::filesystem::path file_name(std::string name, const char* fallback);

[[nodiscard]] std::string to_utf8(const std::filesystem::path& path);
[[nodiscard]] std::filesystem::path from_utf8(const std::string& text);

} // namespace tracker::editor
