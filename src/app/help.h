#pragma once

#include "app/shortcuts.h"

#include <span>
#include <string>
#include <string_view>

namespace tracker::app {

struct HelpTopic {
    const char* title = "";
    /// Paragraphs, one per line. An action's ID in brackets, such as [song.save], stands for its
    /// shortcut.
    std::string_view text;
};

[[nodiscard]] std::span<const HelpTopic> help_topics();
/// Puts in the shortcuts. What isn't an action stays as it is.
[[nodiscard]] std::string help_text(std::string_view text, const Shortcuts& shortcuts);

} // namespace tracker::app
