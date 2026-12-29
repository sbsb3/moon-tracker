#include "formats/import_result.h"

#include <format>
#include <utility>

namespace tracker::formats {

void IssueList::add(IssueKind kind, std::string message, std::size_t offset, std::size_t count) {
    const auto found = index_.find(message);
    if (found != index_.end()) {
        issues_[found->second].count += count;
    } else if (issues_.size() < max_issues) {
        index_.emplace(message, issues_.size());
        issues_.push_back({kind, std::move(message), count, offset});
    } else {
        suppressed_ += count;
    }
}

void IssueList::damaged(std::string message, std::size_t offset, std::size_t count) {
    add(IssueKind::damaged, std::move(message), offset, count);
}

std::vector<ImportIssue> IssueList::take() {
    if (suppressed_ > 0) {
        issues_.push_back({IssueKind::damaged, "further issues not listed", suppressed_, 0});
    }
    return std::move(issues_);
}

std::string printable(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        // U+0080 to U+009F are control characters too; in UTF-8 they start with C2.
        const bool c1 = c == 0xC2 && i + 1 < text.size() &&
                        static_cast<unsigned char>(text[i + 1]) >= 0x80 &&
                        static_cast<unsigned char>(text[i + 1]) < 0xA0;
        // A lone 80 to 9F byte is a control character to terminals that don't use UTF-8, but it's
        // also a normal continuation byte, so only the first byte after ASCII is escaped.
        const bool stray =
            c >= 0x80 && c < 0xC0 && (i == 0 || static_cast<unsigned char>(text[i - 1]) < 0x80);
        if (c < 0x20 || c == 0x7F || c1 || stray) {
            result += std::format("\\x{:02X}", c);
            if (c1) {
                ++i;
                result += std::format("\\x{:02X}", static_cast<unsigned char>(text[i]));
            }
        } else {
            result.push_back(text[i]);
        }
    }
    return result;
}

} // namespace tracker::formats
