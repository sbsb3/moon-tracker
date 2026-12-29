#pragma once

#include <algorithm>
#include <cstdint>

namespace tracker::app {

/// How the program looks after the user's songs.
struct FileSettings {
    static constexpr std::int32_t max_autosave = 3600;

    bool reopen = false;                ///< Begin with the song that was open last.
    bool keep_previous = false;         ///< Keep the old file whenever a song is saved over it.
    std::int32_t autosave_seconds = 60; ///< 0 for never.

    void set_autosave(std::int64_t seconds) {
        // Each copy takes time, so not all the time.
        constexpr std::int64_t shortest = 10;
        autosave_seconds = seconds <= 0 ? 0
                                        : static_cast<std::int32_t>(std::clamp<std::int64_t>(
                                              seconds, shortest, max_autosave));
    }

    bool operator==(const FileSettings&) const = default;
};

} // namespace tracker::app
