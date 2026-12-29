#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace tracker::app {

/// Red in the lowest byte, then green, blue and alpha. The same as Dear ImGui's ImU32, which isn't
/// used here so that themes can be read without it.
using PackedColor = std::uint32_t;

[[nodiscard]] constexpr PackedColor rgb(std::uint32_t red, std::uint32_t green, std::uint32_t blue,
                                        std::uint32_t alpha = 255) noexcept {
    return red | green << 8U | blue << 16U | alpha << 24U;
}
[[nodiscard]] constexpr std::uint32_t alpha_of(PackedColor color) noexcept { return color >> 24U; }

/// The colours of the interface. The defaults are the dark theme.
struct Theme {
    // What the panels draw themselves.
    PackedColor background = rgb(18, 20, 24);
    PackedColor stripe = rgb(26, 29, 35);
    PackedColor beat = rgb(36, 41, 50);
    PackedColor grid = rgb(48, 54, 66);
    PackedColor text = rgb(222, 226, 232);
    PackedColor dim = rgb(98, 106, 120);
    PackedColor note = rgb(238, 241, 245);
    PackedColor velocity = rgb(134, 208, 152);
    PackedColor module = rgb(122, 184, 238);
    PackedColor controller = rgb(232, 178, 104);
    PackedColor effect = rgb(226, 134, 160);
    PackedColor value = rgb(206, 198, 162);
    PackedColor selection = rgb(70, 110, 170, 110);
    PackedColor cursor = rgb(255, 196, 84);
    PackedColor cursor_fill = rgb(255, 196, 84, 70);
    PackedColor level_bar = rgb(134, 208, 152, 70); ///< Behind cells, while levels are drawn.
    PackedColor playhead = rgb(96, 200, 140, 70);
    PackedColor playhead_line = rgb(110, 220, 156);
    PackedColor pattern = rgb(48, 56, 70);
    PackedColor same_pattern = rgb(58, 84, 122); ///< The selected one and its clones.
    PackedColor link = rgb(112, 124, 146);
    PackedColor output = rgb(92, 74, 52);
    PackedColor synth = rgb(48, 86, 74);
    PackedColor other_module = rgb(58, 70, 108);
    PackedColor unknown_module = rgb(88, 50, 54);
    PackedColor white_key = rgb(206, 210, 216);
    PackedColor black_key = rgb(30, 33, 40);
    PackedColor brush_key = rgb(104, 184, 128); ///< In the brush.
    PackedColor key_text = rgb(70, 76, 88);
    PackedColor level = rgb(96, 200, 140);
    PackedColor clipping = rgb(232, 92, 84);
    /// Behind the bars of controllers. Neighbours that belong together share one.
    std::array<PackedColor, 4> controller_groups{rgb(44, 82, 102), rgb(84, 66, 108),
                                                 rgb(52, 88, 66), rgb(104, 74, 48)};
    PackedColor toolbar = rgb(33, 37, 45);
    PackedColor hover = rgb(255, 255, 255, 22); ///< Over the bar of a controller.
    PackedColor divider = rgb(64, 76, 98);      ///< Under the mouse.

    // Windows and widgets.
    PackedColor window = rgb(23, 26, 31);
    PackedColor panel = rgb(31, 33, 41);
    PackedColor popup = rgb(33, 36, 43, 250);
    PackedColor field = rgb(46, 51, 61);
    PackedColor button = rgb(56, 66, 84);
    PackedColor border = rgb(110, 110, 128, 128);

    bool operator==(const Theme&) const = default;
};

/// The themes to choose from. Each can be changed.
enum class ThemeBase : std::uint8_t { dark, light, contrast, count };
inline constexpr std::size_t theme_count = static_cast<std::size_t>(ThemeBase::count);

struct ThemeInfo {
    std::string_view id; ///< In files. Permanent once released.
    const char* label = "";
};
[[nodiscard]] const ThemeInfo& info(ThemeBase base);
[[nodiscard]] std::optional<ThemeBase> find_theme(std::string_view id);
/// As it comes with the program.
[[nodiscard]] const Theme& original(ThemeBase base);

enum class ColorGroup : std::uint8_t { windows, pattern, timeline, modules, keyboard, count };

/// One of the colours, for files and for the settings.
struct ColorInfo {
    std::string_view id; ///< In files. Permanent once released.
    const char* label = "";
    ColorGroup group = ColorGroup::windows;
    PackedColor& (*of)(Theme& theme) = nullptr;
    bool translucent = false; ///< It lies over other things. The others are always opaque.

    [[nodiscard]] PackedColor get(const Theme& theme) const {
        return of(const_cast<Theme&>(theme)); // Only read.
    }
    void set(Theme& theme, PackedColor color) const {
        of(theme) = translucent ? color : color | rgb(0, 0, 0);
    }
};
[[nodiscard]] std::span<const ColorInfo> theme_colors();

/// "#RRGGBB", with two more digits for the alpha if it isn't opaque.
[[nodiscard]] std::string color_text(PackedColor color);
[[nodiscard]] std::optional<PackedColor> parse_color(std::string_view text);

/// Which theme is used, and all of them with the user's changes.
struct ThemeSettings {
    ThemeBase base = ThemeBase::dark;
    std::array<Theme, theme_count> themes{original(ThemeBase::dark), original(ThemeBase::light),
                                          original(ThemeBase::contrast)};

    [[nodiscard]] Theme& current() { return themes.at(static_cast<std::size_t>(base)); }
    [[nodiscard]] const Theme& current() const { return themes.at(static_cast<std::size_t>(base)); }

    bool operator==(const ThemeSettings&) const = default;
};

/// A file with a single theme. It has every colour, so that it looks the same in later versions.
[[nodiscard]] std::string write_theme(ThemeBase base, const Theme& theme);

struct ReadTheme {
    ThemeBase base = ThemeBase::dark;
    std::optional<Theme> theme;
    std::string error; ///< Says why, if there is no theme.
};
/// Colours that are missing or unreadable are those of the original.
[[nodiscard]] ReadTheme read_theme(std::string_view json);

} // namespace tracker::app
