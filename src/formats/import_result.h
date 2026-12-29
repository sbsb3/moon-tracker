#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tracker::formats {

enum class IssueKind {
    damaged,     ///< The file contradicts itself or is cut short.
    unsupported, ///< Understood, but outside what the engine is planned to play so far.
    unknown,     ///< Not understood. The data is kept.
};

/// Repeated issues are merged into one.
struct ImportIssue {
    IssueKind kind = IssueKind::damaged;
    std::string message; ///< Printable, even when it quotes the file.
    std::size_t count = 1;
    std::size_t offset = 0; ///< File position of the first occurrence.
};

template <typename T> struct ImportResult {
    std::optional<T> value; ///< Empty if the file was rejected; `error` then says why.
    std::string error;
    std::vector<ImportIssue> issues;
};

/// Collects issues, merging those with the same message.
class IssueList {
public:
    static constexpr std::size_t max_issues = 1000;

    void add(IssueKind kind, std::string message, std::size_t offset, std::size_t count = 1);
    void damaged(std::string message, std::size_t offset, std::size_t count = 1);

    /// Leaves the list unusable.
    [[nodiscard]] std::vector<ImportIssue> take();

private:
    std::vector<ImportIssue> issues_;
    std::map<std::string, std::size_t> index_;
    std::size_t suppressed_ = 0;
};

/// Escapes control characters, so that text from a file can't drive a terminal.
[[nodiscard]] std::string printable(std::string_view text);

} // namespace tracker::formats
