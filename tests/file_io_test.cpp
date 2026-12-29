#include "formats/file_io.h"
#include "tests/temporary_folder.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <ostream> // doctest prints strings with it.
#include <span>
#include <string_view>

using namespace tracker::formats;
namespace fs = std::filesystem;

using tracker::tests::TemporaryFolder;

namespace {

/// A new folder that is removed at the end.
std::span<const std::byte> bytes_of(std::string_view text) {
    return std::as_bytes(std::span(text));
}

bool contains(const fs::path& path, std::string_view text) {
    const auto file = read_file(path);
    return file.error.empty() && std::ranges::equal(file.bytes, bytes_of(text));
}

} // namespace

TEST_CASE("files are created and replaced") {
    const TemporaryFolder folder;
    const auto path = folder.path / fs::path(u8"s\u00F6ng.tracker");
    CHECK(replace_file(path, bytes_of("one")) == "");
    CHECK(contains(path, "one"));
    CHECK(replace_file(path, bytes_of("")) == "");
    CHECK(contains(path, ""));
    // A temporary file from an earlier crash is in the way.
    auto left_over = path;
    left_over += ".0.tmp";
    CHECK(replace_file(left_over, bytes_of("old")) == "");
    CHECK(replace_file(path, bytes_of("two")) == "");
    CHECK(contains(path, "two"));
    CHECK(contains(left_over, "old"));
    CHECK(folder.count() == 2);
}

TEST_CASE("a file that can't be written leaves nothing behind") {
    const TemporaryFolder folder;
    CHECK(replace_file(folder.path, bytes_of("x")) != "");
    CHECK(replace_file(folder.path / "missing" / "file", bytes_of("x")) != "");
    CHECK(folder.count() == 0);
    CHECK(read_file(folder.path / "missing").error != "");
}

TEST_CASE("saving through a symbolic link keeps the link") {
    const TemporaryFolder folder;
    const auto file = folder.path / "file";
    const auto link = folder.path / "link";
    CHECK(replace_file(file, bytes_of("one")) == "");
    std::error_code error;
    fs::create_symlink(file, link, error);
    if (error) {
        return; // Windows needs a special right for this.
    }
    CHECK(replace_file(link, bytes_of("two")) == "");
    CHECK(fs::is_symlink(link));
    CHECK(contains(file, "two"));
}
