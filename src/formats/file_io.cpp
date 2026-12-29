#include "formats/file_io.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <fstream>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace tracker::formats {
namespace {

constexpr std::uintmax_t max_file_size = std::uintmax_t{1} << 30U;
constexpr int max_attempts = 100;

#ifdef _WIN32

std::error_code last_error() { return {static_cast<int>(GetLastError()), std::system_category()}; }

/// A new file, open for writing.
class NewFile {
public:
    /// Fails with file_exists if the file exists.
    std::error_code create(const std::filesystem::path& path, const std::filesystem::path&) {
        handle_ = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
        return handle_ == INVALID_HANDLE_VALUE ? last_error() : std::error_code{};
    }
    std::error_code write(std::span<const std::byte> bytes) {
        while (!bytes.empty()) {
            const auto count = static_cast<DWORD>(std::min<std::size_t>(bytes.size(), 1U << 20U));
            DWORD written = 0;
            if (WriteFile(handle_, bytes.data(), count, &written, nullptr) == 0) {
                return last_error();
            }
            bytes = bytes.subspan(written);
        }
        return FlushFileBuffers(handle_) == 0 ? last_error() : std::error_code{};
    }
    std::error_code close() { return CloseHandle(handle_) == 0 ? last_error() : std::error_code{}; }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

std::error_code move_over(const std::filesystem::path& from, const std::filesystem::path& to) {
    return MoveFileExW(from.c_str(), to.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == 0
               ? last_error()
               : std::error_code{};
}

#else

std::error_code last_error() { return {errno, std::generic_category()}; }

std::error_code flush(int file) {
#ifdef __APPLE__
    // fsync leaves the data in the drive's cache there. Not every file system has this.
    if (fcntl(file, F_FULLFSYNC) == 0) {
        return {};
    }
#endif
    return fsync(file) == 0 ? std::error_code{} : last_error();
}

/// A new file, open for writing.
class NewFile {
public:
    /// Fails with file_exists if the file exists. Copies the permissions of `model`, if it exists.
    std::error_code create(const std::filesystem::path& path, const std::filesystem::path& model) {
        file_ = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
        if (file_ < 0) {
            return last_error();
        }
        struct stat info{};
        if (stat(model.c_str(), &info) == 0) {
            // Failing here isn't worth losing the user's work.
            static_cast<void>(fchmod(file_, info.st_mode & 0777U));
        }
        return {};
    }
    std::error_code write(std::span<const std::byte> bytes) {
        while (!bytes.empty()) {
            const auto written = ::write(file_, bytes.data(), bytes.size());
            if (written < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return last_error();
            }
            bytes = bytes.subspan(static_cast<std::size_t>(written));
        }
        return flush(file_);
    }
    std::error_code close() { return ::close(file_) == 0 ? std::error_code{} : last_error(); }

private:
    int file_ = -1;
};

std::error_code move_over(const std::filesystem::path& from, const std::filesystem::path& to) {
    if (rename(from.c_str(), to.c_str()) != 0) {
        return last_error();
    }
    // Makes the new name durable. The file is complete either way, so ignore errors.
    const auto folder = to.has_parent_path() ? to.parent_path() : std::filesystem::path(".");
    if (const int file = open(folder.c_str(), O_RDONLY | O_CLOEXEC); file >= 0) {
        static_cast<void>(flush(file));
        static_cast<void>(::close(file));
    }
    return {};
}

#endif

} // namespace

FileContents read_file(const std::filesystem::path& path) {
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error) {
        return {{}, "can't read the file: " + error.message()};
    }
    if (size > max_file_size) {
        return {{}, "the file is larger than 1 GiB"};
    }
    FileContents result;
    result.bytes.resize(static_cast<std::size_t>(size));
    std::ifstream stream(path, std::ios::binary);
    if (!stream.read(reinterpret_cast<char*>(result.bytes.data()),
                     static_cast<std::streamsize>(size))) {
        return {{}, "can't read the file"};
    }
    return result;
}

std::string replace_file(const std::filesystem::path& path, std::span<const std::byte> bytes) {
    // Replace what a symbolic link leads to, not the link.
    std::error_code error;
    auto target = std::filesystem::canonical(path, error);
    if (error) {
        target = path;
    }
    if (std::filesystem::is_directory(target, error)) {
        return "can't write the file: it is a folder";
    }

    NewFile file;
    std::filesystem::path temporary;
    for (int attempt = 0; attempt < max_attempts; ++attempt) {
        temporary = target;
        temporary += std::format(".{}.tmp", attempt);
        error = file.create(temporary, target);
        if (error != std::errc::file_exists) {
            break;
        }
    }
    if (error) {
        return "can't create a temporary file: " + error.message();
    }
    error = file.write(bytes);
    if (const auto close_error = file.close(); !error) {
        error = close_error;
    }
    if (!error) {
        error = move_over(temporary, target);
    }
    if (error) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return "can't write the file: " + error.message();
    }
    return {};
}

} // namespace tracker::formats
