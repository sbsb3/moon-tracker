#include "app/theme.h"

#include "formats/json.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <system_error>

namespace tracker::app {

namespace {

constexpr std::string_view file_format = "tracker-theme";
constexpr std::int64_t file_version = 1;

Theme light_theme() {
    Theme theme;
    theme.background = rgb(250, 250, 248);
    theme.stripe = rgb(241, 242, 243);
    theme.beat = rgb(226, 230, 236);
    theme.grid = rgb(196, 201, 210);
    theme.text = rgb(28, 32, 40);
    theme.dim = rgb(112, 118, 130);
    theme.note = rgb(16, 20, 28);
    theme.velocity = rgb(20, 104, 48);
    theme.module = rgb(16, 88, 160);
    theme.controller = rgb(140, 76, 0);
    theme.effect = rgb(164, 32, 84);
    theme.value = rgb(98, 82, 20);
    theme.selection = rgb(80, 140, 220, 80);
    theme.cursor = rgb(150, 62, 0);
    theme.cursor_fill = rgb(240, 140, 30, 80);
    theme.level_bar = rgb(60, 170, 90, 80);
    theme.playhead = rgb(50, 180, 100, 70);
    theme.playhead_line = rgb(16, 136, 70);
    theme.pattern = rgb(208, 214, 224);
    theme.same_pattern = rgb(164, 194, 232);
    theme.link = rgb(128, 138, 156);
    theme.output = rgb(238, 212, 172);
    theme.synth = rgb(176, 220, 202);
    theme.other_module = rgb(190, 204, 238);
    theme.unknown_module = rgb(240, 192, 192);
    theme.white_key = rgb(255, 255, 255);
    theme.black_key = rgb(52, 56, 66);
    theme.brush_key = rgb(22, 122, 62);
    theme.key_text = rgb(84, 90, 102);
    theme.level = rgb(34, 150, 84);
    theme.clipping = rgb(200, 36, 28);
    theme.controller_groups = {rgb(172, 212, 232), rgb(214, 198, 236), rgb(184, 222, 194),
                               rgb(238, 210, 178)};
    theme.toolbar = rgb(214, 218, 226);
    theme.hover = rgb(0, 0, 0, 20);
    theme.divider = rgb(166, 184, 212);
    theme.window = rgb(236, 238, 241);
    theme.panel = rgb(228, 231, 236);
    theme.popup = rgb(250, 251, 252, 252);
    theme.field = rgb(208, 213, 222);
    theme.button = rgb(188, 200, 220);
    theme.border = rgb(90, 96, 110, 110);
    return theme;
}

Theme contrast_theme() {
    Theme theme;
    theme.background = rgb(0, 0, 0);
    theme.stripe = rgb(14, 14, 14);
    theme.beat = rgb(34, 34, 34);
    theme.grid = rgb(120, 120, 120);
    theme.text = rgb(255, 255, 255);
    theme.dim = rgb(184, 184, 184);
    theme.note = rgb(255, 255, 255);
    theme.velocity = rgb(110, 255, 140);
    theme.module = rgb(120, 210, 255);
    theme.controller = rgb(255, 190, 90);
    theme.effect = rgb(255, 160, 200);
    theme.value = rgb(255, 255, 150);
    theme.selection = rgb(40, 110, 255, 130);
    theme.cursor = rgb(255, 230, 0);
    theme.cursor_fill = rgb(255, 230, 0, 80);
    theme.level_bar = rgb(110, 255, 140, 80);
    theme.playhead = rgb(0, 220, 110, 80);
    theme.playhead_line = rgb(0, 255, 130);
    theme.pattern = rgb(50, 50, 50);
    theme.same_pattern = rgb(0, 62, 140);
    theme.link = rgb(200, 200, 200);
    theme.output = rgb(92, 52, 0);
    theme.synth = rgb(0, 74, 48);
    theme.other_module = rgb(24, 42, 124);
    theme.unknown_module = rgb(116, 0, 16);
    theme.white_key = rgb(255, 255, 255);
    theme.black_key = rgb(0, 0, 0);
    theme.brush_key = rgb(0, 224, 110);
    theme.key_text = rgb(0, 0, 0);
    theme.level = rgb(0, 230, 110);
    theme.clipping = rgb(255, 90, 80);
    theme.controller_groups = {rgb(0, 62, 96), rgb(72, 28, 112), rgb(0, 74, 34), rgb(98, 50, 0)};
    theme.toolbar = rgb(38, 38, 38);
    theme.hover = rgb(255, 255, 255, 40);
    theme.divider = rgb(0, 84, 180);
    theme.window = rgb(0, 0, 0);
    theme.panel = rgb(10, 10, 10);
    theme.popup = rgb(0, 0, 0);
    theme.field = rgb(48, 48, 48);
    theme.button = rgb(0, 58, 128);
    theme.border = rgb(255, 255, 255, 200);
    return theme;
}

using enum ColorGroup;

// NOLINTNEXTLINE: the shortest way to name each member once.
#define TRACKER_COLOR(id, label, group, member)                                                    \
    ColorInfo{id, label, group, [](Theme& theme) -> PackedColor& { return theme.member; },         \
              alpha_of(Theme{}.member) != 255}

constexpr std::array colors{
    TRACKER_COLOR("text", "Text", windows, text),
    TRACKER_COLOR("dim", "Less important text", windows, dim),
    TRACKER_COLOR("background", "Background of the panels", windows, background),
    TRACKER_COLOR("cursor", "Cursor and focus", windows, cursor),
    TRACKER_COLOR("selection", "Selection", windows, selection),
    TRACKER_COLOR("toolbar", "Toolbars", windows, toolbar),
    TRACKER_COLOR("divider", "Dividers under the mouse", windows, divider),
    TRACKER_COLOR("window", "Window", windows, window),
    TRACKER_COLOR("panel", "Panels", windows, panel),
    TRACKER_COLOR("popup", "Menus and dialogs", windows, popup),
    TRACKER_COLOR("field", "Fields", windows, field),
    TRACKER_COLOR("button", "Buttons", windows, button),
    TRACKER_COLOR("border", "Borders", windows, border),
    TRACKER_COLOR("stripe", "Every other track", pattern, stripe),
    TRACKER_COLOR("beat", "Beats", pattern, beat),
    TRACKER_COLOR("grid", "Lines and empty cells", pattern, grid),
    TRACKER_COLOR("note", "Notes", pattern, note),
    TRACKER_COLOR("velocity", "Velocities", pattern, velocity),
    TRACKER_COLOR("module", "Module numbers", pattern, module),
    TRACKER_COLOR("controller", "Controllers", pattern, controller),
    TRACKER_COLOR("effect", "Effects", pattern, effect),
    TRACKER_COLOR("value", "Values", pattern, value),
    TRACKER_COLOR("cursor_fill", "Cell at the cursor", pattern, cursor_fill),
    TRACKER_COLOR("level_bar", "Drawn levels", pattern, level_bar),
    TRACKER_COLOR("playhead", "Line that plays", pattern, playhead),
    TRACKER_COLOR("playhead_line", "Place that plays", timeline, playhead_line),
    TRACKER_COLOR("pattern", "Patterns", timeline, pattern),
    TRACKER_COLOR("same_pattern", "Selected pattern and its clones", timeline, same_pattern),
    TRACKER_COLOR("link", "Links", modules, link),
    TRACKER_COLOR("output", "Output", modules, output),
    TRACKER_COLOR("synth", "Synths", modules, synth),
    TRACKER_COLOR("other_module", "Other modules", modules, other_module),
    TRACKER_COLOR("unknown_module", "Unknown modules", modules, unknown_module),
    TRACKER_COLOR("level", "Levels", modules, level),
    TRACKER_COLOR("clipping", "Levels that clip", modules, clipping),
    TRACKER_COLOR("controllers_1", "Controllers, 1st group", modules, controller_groups[0]),
    TRACKER_COLOR("controllers_2", "Controllers, 2nd group", modules, controller_groups[1]),
    TRACKER_COLOR("controllers_3", "Controllers, 3rd group", modules, controller_groups[2]),
    TRACKER_COLOR("controllers_4", "Controllers, 4th group", modules, controller_groups[3]),
    TRACKER_COLOR("hover", "Controllers under the mouse", modules, hover),
    TRACKER_COLOR("white_key", "White keys", keyboard, white_key),
    TRACKER_COLOR("black_key", "Black keys", keyboard, black_key),
    TRACKER_COLOR("brush_key", "Keys in the brush", keyboard, brush_key),
    TRACKER_COLOR("key_text", "Names of the keys", keyboard, key_text),
};
#undef TRACKER_COLOR
static_assert(colors.size() * sizeof(PackedColor) == sizeof(Theme), "a colour is missing");

constexpr std::array<ThemeInfo, theme_count> theme_infos{
    {{"dark", "Dark"}, {"light", "Light"}, {"contrast", "High contrast"}}};

} // namespace

const ThemeInfo& info(ThemeBase base) { return theme_infos.at(static_cast<std::size_t>(base)); }

std::optional<ThemeBase> find_theme(std::string_view id) {
    for (std::size_t i = 0; i < theme_infos.size(); ++i) {
        if (theme_infos[i].id == id) {
            return static_cast<ThemeBase>(i);
        }
    }
    return std::nullopt;
}

const Theme& original(ThemeBase base) {
    static const std::array<Theme, theme_count> themes{Theme{}, light_theme(), contrast_theme()};
    return themes.at(static_cast<std::size_t>(base));
}

std::span<const ColorInfo> theme_colors() { return colors; }

std::string color_text(PackedColor color) {
    auto text = std::format("#{:02X}{:02X}{:02X}", color & 0xFFU, (color >> 8U) & 0xFFU,
                            (color >> 16U) & 0xFFU);
    return alpha_of(color) == 255 ? text : text + std::format("{:02X}", alpha_of(color));
}

std::optional<PackedColor> parse_color(std::string_view text) {
    if ((text.size() != 7 && text.size() != 9) || text[0] != '#') {
        return std::nullopt;
    }
    std::uint32_t digits = 0;
    const char* const end = text.data() + text.size();
    if (const auto result = std::from_chars(text.data() + 1, end, digits, 16);
        result.ec != std::errc{} || result.ptr != end) {
        return std::nullopt;
    }
    if (text.size() == 7) {
        digits = digits << 8U | 0xFFU;
    }
    return rgb(digits >> 24U, (digits >> 16U) & 0xFFU, (digits >> 8U) & 0xFFU, digits & 0xFFU);
}

std::string write_theme(ThemeBase base, const Theme& theme) {
    auto out = std::format("{{\n  \"format\": \"{}\",\n  \"version\": {},\n  \"base\": \"{}\",\n  "
                           "\"colors\": {{",
                           file_format, file_version, info(base).id);
    bool first = true;
    for (const auto& color : colors) {
        out += std::format("{}\n    \"{}\": \"{}\"", first ? "" : ",", color.id,
                           color_text(color.get(theme)));
        first = false;
    }
    return out + "\n  }\n}\n";
}

ReadTheme read_theme(std::string_view json) {
    ReadTheme result;
    const auto root = formats::parse_json(json);
    if (!root.value) {
        result.error = root.error;
        return result;
    }
    const auto member = [&](std::string_view name) -> const formats::JsonValue* {
        const auto found = std::ranges::find(root.value->children, name, &formats::JsonValue::name);
        return found == root.value->children.end() ? nullptr : &*found;
    };
    const auto* const format = member("format");
    if (format == nullptr || format->as_string() != file_format) {
        result.error = "this isn't a theme";
        return result;
    }
    const auto* const version = member("version");
    if (version == nullptr || version->as_integer() != file_version) {
        result.error = "the theme is from a later version of the program";
        return result;
    }
    if (const auto* const base = member("base")) {
        result.base = find_theme(base->as_string().value_or("")).value_or(ThemeBase::dark);
    }
    result.theme = original(result.base);
    if (const auto* const values = member("colors")) {
        for (const auto& value : values->children) {
            const auto found = std::ranges::find(colors, value.name, &ColorInfo::id);
            const auto color = parse_color(value.as_string().value_or(""));
            if (found != colors.end() && color) {
                found->set(*result.theme, *color);
            }
        }
    }
    return result;
}

} // namespace tracker::app
