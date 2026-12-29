#include "app/toolbar.h"

#include <algorithm>
#include <optional>

namespace tracker::app {

namespace {

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

std::string_view trimmed(std::string_view text) {
    constexpr std::string_view spaces = " \t\r\n";
    const auto from = text.find_first_not_of(spaces);
    return from == std::string_view::npos
               ? std::string_view()
               : text.substr(from, text.find_last_not_of(spaces) - from + 1);
}

std::optional<ToolbarItem> read_item(std::string_view text) {
    ToolbarItem item;
    if (const auto slash = text.find('/'); slash != std::string_view::npos) {
        item.label = trimmed(text.substr(slash + 1));
        text = trimmed(text.substr(0, slash));
    }
    if (text.empty()) {
        return std::nullopt;
    }
    std::string name(text);
    std::ranges::transform(name, name.begin(), lower);
    for (const auto& known : toolbar_names()) {
        if (known.name == name) {
            item.element = known.element;
            item.action = known.action;
            return item;
        }
    }
    for (std::size_t i = 0; i < action_count; ++i) {
        const auto& action = info(static_cast<Action>(i));
        if (action.id == name) {
            item.action = action.action;
            return item;
        }
    }
    if (const auto chord = parse_chord(text, true)) {
        item.element = ToolbarElement::chord;
        item.chord = *chord;
        return item;
    }
    return std::nullopt;
}

} // namespace

const std::vector<ToolbarName>& toolbar_names() {
    using enum ToolbarElement;
    static const std::vector<ToolbarName> names{
        {"play", action, Action::play_from_cursor, "Play from the cursor"},
        {"play2", action, Action::play_song, "Play from the start"},
        {"play3", action, Action::play_pattern, "Play the pattern"},
        {"stop", action, Action::stop, "Stop"},
        {"rec", action, Action::record, "Record"},
        {"vol", volume, Action::count, "Volume of the song"},
        {"svol", short_volume, Action::count, "The same, but shorter"},
        {"lev", level, Action::count, "Level of the output"},
        {"undo", action, Action::undo, "Undo"},
        {"redo", action, Action::redo, "Redo"},
        {"cut", action, Action::cut, "Cut"},
        {"copy", action, Action::copy, "Copy"},
        {"paste", action, Action::paste, "Paste"},
        {"dup", duplicate, Action::count, "Duplicate what is selected"},
        {"bpm", tempo, Action::count, "Tempo"},
        {"bpmtpl", tempo_and_ticks, Action::count, "Tempo and ticks per line"},
        {"clock", clock, Action::count, "The time of day"},
        {"state", state, Action::count, "What plays, and where"},
        {"cpu", load, Action::count, "Processor use"},
        {"cpu2", module_load, Action::count, "The same, and a click lists the modules"},
    };
    return names;
}

Toolbar parse_toolbar(std::string_view text) {
    Toolbar toolbar;
    text = text.substr(0, Toolbar::max_text); // It may come from a damaged file.
    bool from_right = false;
    while (!text.empty()) {
        const auto comma = std::min(text.find(','), text.size());
        const auto name = trimmed(text.substr(0, comma));
        text.remove_prefix(std::min(comma + 1, text.size()));
        if (name == "<" || name == ">") {
            from_right = name == ">";
        } else if (auto item = read_item(name)) {
            item->from_right = from_right;
            toolbar.items.push_back(std::move(*item));
        } else if (!name.empty()) {
            toolbar.unknown.emplace_back(name);
        }
    }
    return toolbar;
}

std::string_view default_toolbar(ToolbarPlace place) {
    switch (place) {
    case ToolbarPlace::upper:
        return "undo, redo, bpmtpl, vol, lev, >, stop, play3, play, play2, rec";
    case ToolbarPlace::lower:
        return "clock, state, >, cpu";
    default:
        return "cut, copy, paste, dup, undo, redo";
    }
}

} // namespace tracker::app
