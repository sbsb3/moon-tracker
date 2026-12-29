#pragma once

#include "app/file_settings.h"
#include "app/layout.h"
#include "app/module_look.h"
#include "app/pattern_look.h"
#include "app/platform.h"
#include "app/record_settings.h"
#include "app/shortcuts.h"
#include "app/theme.h"
#include "app/timeline_look.h"
#include "app/toolbar.h"
#include "app/window_settings.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace tracker::app {

struct Settings {
    static constexpr float min_scale = 0.5F;
    static constexpr float max_scale = 4.0F;
    static constexpr std::size_t max_recent = 10;

    float scale = 1.0F; ///< Of text and everything around it.
    bool keyboard = true;
    std::int32_t keyboard_size = 1; ///< 1 to 4; see KeyboardView.
    static constexpr std::int32_t max_keyboard_size = 4;
    Arrangement layout;
    Arrangement full_layout; ///< The last one that showed all panels.
    PatternLook pattern;
    ModuleLook modules;
    TimelineLook timeline;
    RecordSettings record;
    FileSettings files;
    SoundSettings sound;
    WindowSettings window;
    ThemeSettings theme;
    ToolbarSettings toolbars;
    Shortcuts shortcuts;
    std::vector<std::filesystem::path> recent; ///< The latest first.

    void set_scale(float value);
    void set_keyboard_size(std::int64_t value);
    void add_recent(const std::filesystem::path& path);
};

[[nodiscard]] std::string write_settings(const Settings& settings);
/// Ignores whatever it doesn't understand, and uses defaults for it.
[[nodiscard]] Settings read_settings(std::string_view json);

[[nodiscard]] Settings load_settings(const std::filesystem::path& file);
/// Returns an error, or nothing.
[[nodiscard]] std::string save_settings(const Settings& settings,
                                        const std::filesystem::path& file);

} // namespace tracker::app
