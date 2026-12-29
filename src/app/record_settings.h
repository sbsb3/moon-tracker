#pragma once

#include "editor/recording.h"

namespace tracker::app {

/// How live playing is recorded.
struct RecordSettings {
    editor::RecordOptions options;
    bool metronome = false; ///< Clicks on the beats meanwhile.

    bool operator==(const RecordSettings&) const = default;
};

} // namespace tracker::app
