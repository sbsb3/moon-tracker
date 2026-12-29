#include "core/pattern_edit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <utility>

namespace tracker::core {

namespace {

/// Cells store the number plus one.
constexpr std::size_t highest_module = 0xFFFF;

constexpr std::int32_t semitone_value = 256;
constexpr std::int32_t lowest_pitch = 0x7800; ///< Of "set pitch": C0.
constexpr std::int32_t controller_max = 0x8000;
constexpr std::array fields{Field::note,       Field::velocity, Field::module,
                            Field::controller, Field::effect,   Field::value};

std::size_t index_of(const Pattern& pattern, std::uint32_t track, std::uint32_t line) {
    return std::size_t{line} * pattern.tracks + track;
}

/// Gives a damaged pattern all the events that its size promises.
void complete(Pattern& pattern) {
    pattern.events.resize(std::size_t{pattern.tracks} * pattern.lines);
}

/// The part of a block that lies in the pattern.
Block inside(const Pattern& pattern, Block block) {
    block.track = std::min(block.track, pattern.tracks);
    block.line = std::min(block.line, pattern.lines);
    block.tracks = std::min(block.tracks, pattern.tracks - block.track);
    block.lines = std::min(block.lines, pattern.lines - block.line);
    return block;
}

template <typename Function>
void for_each_cell(Pattern& pattern, const Block& block, Function function) {
    complete(pattern);
    const auto part = inside(pattern, block);
    for (std::uint32_t line = part.line; line < part.line + part.lines; ++line) {
        for (std::uint32_t track = part.track; track < part.track + part.tracks; ++track) {
            function(pattern.events[index_of(pattern, track, line)]);
        }
    }
}

bool is_named_note(const NoteEvent& event) { return event.note >= 1 && event.note <= highest_note; }

bool has_control(const NoteEvent& event) { return event.controller != 0 || event.effect != 0; }

void copy_fields(const NoteEvent& from, NoteEvent& to, Columns columns) {
    for (const auto field : fields) {
        if (columns.contains(field)) {
            set_field(to, field, field_value(from, field));
        }
    }
}

/// Calls a function with every copied cell that has a place in the pattern, and that place.
template <typename Function>
void for_each_pasted(Pattern& pattern, std::uint32_t track, std::uint32_t line, const Clip& clip,
                     Function function) {
    const auto part = inside(pattern, {track, line, clip.tracks, clip.lines});
    complete(pattern);
    for (std::uint32_t row = 0; row < part.lines; ++row) {
        for (std::uint32_t column = 0; column < part.tracks; ++column) {
            function(clip.events[std::size_t{row} * clip.tracks + column],
                     pattern.events[index_of(pattern, track + column, line + row)]);
        }
    }
}

/// Gives the lines of a block a new order. `source` returns where a line comes from.
template <typename Source>
void reorder(Pattern& pattern, const Block& block, Columns columns, Source source) {
    const auto clip = copy_block(pattern, block);
    for (std::uint32_t line = 0; line < clip.lines; ++line) {
        for (std::uint32_t track = 0; track < clip.tracks; ++track) {
            const auto& from =
                clip.events[std::size_t{source(line, clip.lines)} * clip.tracks + track];
            copy_fields(from, *cell(pattern, block.track + track, block.line + line), columns);
        }
    }
}

/// Where a transition is, from 0 to 1, after a part of the block.
double position(const Transition& transition, double part) {
    const auto legs = std::max<double>(transition.repeats, 1) * (transition.ping_pong ? 2 : 1);
    const double leg = std::min(std::floor(part * legs), legs - 1);
    double x = part * legs - leg;
    if (transition.ping_pong && std::fmod(leg, 2.0) != 0.0) {
        x = 1 - x;
    }
    switch (transition.curve) {
    case Curve::slow_start:
        return x * x;
    case Curve::slow_end:
        return x * (2 - x);
    case Curve::s_shape:
        return x * x * (3 - 2 * x);
    default:
        return x;
    }
}

class Noise {
public:
    explicit Noise(const Transition& transition)
        : amount_(std::clamp(transition.noise, 0.0, 1.0)), random_(transition.seed) {}

    /// For a column with this range.
    double next(double range) {
        if (amount_ == 0.0) {
            return 0.0;
        }
        constexpr double half = 2147483648.0;
        return (static_cast<double>(random_()) / half - 1) * amount_ * range;
    }

private:
    double amount_;
    std::mt19937 random_;
};

double noise_range(Field field) {
    switch (field) {
    case Field::note:
        return highest_note;
    case Field::velocity:
        return highest_velocity;
    case Field::value:
        return controller_max;
    default: // Another module or controller isn't "a bit more".
        return 0.0;
    }
}

std::uint32_t rounded(double value, double low, double high) {
    return static_cast<std::uint32_t>(std::lround(std::clamp(value, low, high)));
}

/// Whether a column can be filled between two events.
bool can_interpolate(const NoteEvent& first, const NoteEvent& last, Field field) {
    switch (field) {
    case Field::note:
        return is_named_note(first) && is_named_note(last);
    case Field::value:
        return has_control(first) && first.controller == last.controller &&
               first.effect == last.effect;
    default:
        return field_value(first, field) != 0 && field_value(last, field) != 0;
    }
}

} // namespace

std::uint16_t pitch_value(std::uint8_t note) noexcept {
    return static_cast<std::uint16_t>(
        std::clamp(lowest_pitch - (note - 1) * semitone_value, 0, lowest_pitch));
}

std::uint32_t field_value(const NoteEvent& event, Field field) noexcept {
    switch (field) {
    case Field::note:
        return event.note;
    case Field::velocity:
        return event.velocity;
    case Field::module:
        return event.module;
    case Field::controller:
        return event.controller;
    case Field::effect:
        return event.effect;
    case Field::value:
        break;
    }
    return event.value;
}

void set_field(NoteEvent& event, Field field, std::uint32_t value) noexcept {
    switch (field) {
    case Field::note:
        event.note = static_cast<std::uint8_t>(value);
        break;
    case Field::velocity:
        event.velocity = static_cast<std::uint8_t>(value);
        break;
    case Field::module:
        event.module = static_cast<std::uint16_t>(value);
        break;
    case Field::controller:
        event.controller = static_cast<std::uint8_t>(value);
        break;
    case Field::effect:
        event.effect = static_cast<std::uint8_t>(value);
        break;
    case Field::value:
        event.value = static_cast<std::uint16_t>(value);
        break;
    }
}

std::uint32_t field_limit(Field field) noexcept {
    switch (field) {
    case Field::note:
        return highest_note;
    case Field::velocity:
        return highest_velocity;
    case Field::controller:
    case Field::effect:
        return 0xFF;
    default:
        return 0xFFFF;
    }
}

Pattern make_pattern(std::uint32_t tracks, std::uint32_t lines) {
    Pattern pattern;
    pattern.tracks = std::clamp(tracks, 1U, EditLimits::tracks);
    pattern.lines =
        std::clamp(lines, 1U, std::min(EditLimits::lines, EditLimits::cells / pattern.tracks));
    pattern.height = 32;
    complete(pattern);
    return pattern;
}

std::array<std::byte, 32> make_icon(std::uint32_t seed) {
    std::array<std::byte, 32> icon{};
    auto state = (seed + 1) * 2654435769U;
    // Pixels of double size are easier to tell apart when the icon is small.
    for (int y = 1; y < IconPixel::side / 2 - 1; ++y) {
        for (int x = 1; x < IconPixel::side / 4; ++x) {
            state ^= state << 13U; // Never 0, except for one seed, which gives an empty picture.
            state ^= state >> 17U;
            state ^= state << 5U;
            if ((state >> 16U & 1U) == 0) {
                continue;
            }
            for (const int column : {x * 2, x * 2 + 1}) {
                for (const int row : {y * 2, y * 2 + 1}) {
                    for (const int side : {column, IconPixel::side - 1 - column}) {
                        const IconPixel pixel(side, row);
                        icon[pixel.byte] |= pixel.bit;
                    }
                }
            }
        }
    }
    return icon;
}

NoteEvent* cell(Pattern& pattern, std::uint32_t track, std::uint32_t line) {
    if (track >= pattern.tracks || line >= pattern.lines) {
        return nullptr;
    }
    complete(pattern);
    return &pattern.events[index_of(pattern, track, line)];
}

bool resize_pattern(Pattern& pattern, std::uint32_t tracks, std::uint32_t lines) {
    const auto cells = std::uint64_t{tracks} * lines;
    if (cells == 0 || tracks > std::max(pattern.tracks, EditLimits::tracks) ||
        lines > std::max(pattern.lines, EditLimits::lines) ||
        cells > std::max<std::uint64_t>(std::uint64_t{pattern.tracks} * pattern.lines,
                                        EditLimits::cells)) {
        return false;
    }
    std::vector<NoteEvent> events(std::size_t{tracks} * lines);
    for (std::uint32_t line = 0; line < std::min(lines, pattern.lines); ++line) {
        for (std::uint32_t track = 0; track < std::min(tracks, pattern.tracks); ++track) {
            events[std::size_t{line} * tracks + track] = pattern.event_at(track, line);
        }
    }
    pattern.tracks = tracks;
    pattern.lines = lines;
    pattern.events = std::move(events);
    return true;
}

bool shrink_pattern(Pattern& pattern) {
    if (pattern.lines < 2) {
        return false;
    }
    complete(pattern);
    const auto lines = (pattern.lines + 1) / 2;
    std::vector<NoteEvent> events(std::size_t{pattern.tracks} * lines);
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        for (std::uint32_t track = 0; track < pattern.tracks; ++track) {
            auto& target = events[std::size_t{line / 2} * pattern.tracks + track];
            if (target == NoteEvent{}) {
                target = pattern.events[index_of(pattern, track, line)];
            }
        }
    }
    pattern.lines = lines;
    pattern.events = std::move(events);
    return true;
}

bool expand_pattern(Pattern& pattern) {
    const auto lines = std::uint64_t{pattern.lines} * 2;
    if (lines == 0 || lines > EditLimits::lines || lines * pattern.tracks > EditLimits::cells) {
        return false;
    }
    std::vector<NoteEvent> events(static_cast<std::size_t>(lines * pattern.tracks));
    for (std::uint32_t line = 0; line < pattern.lines; ++line) {
        for (std::uint32_t track = 0; track < pattern.tracks; ++track) {
            events[std::size_t{line} * 2 * pattern.tracks + track] = pattern.event_at(track, line);
        }
    }
    pattern.lines = static_cast<std::uint32_t>(lines);
    pattern.events = std::move(events);
    return true;
}

Clip copy_block(const Pattern& pattern, const Block& block, Columns columns) {
    const auto part = inside(pattern, block);
    Clip clip{part.tracks, part.lines, {}, columns};
    clip.events.reserve(std::size_t{part.tracks} * part.lines);
    for (std::uint32_t line = 0; line < part.lines; ++line) {
        for (std::uint32_t track = 0; track < part.tracks; ++track) {
            copy_fields(pattern.event_at(part.track + track, part.line + line),
                        clip.events.emplace_back(), columns);
        }
    }
    return clip;
}

void clear_block(Pattern& pattern, const Block& block, Columns columns) {
    for_each_cell(pattern, block, [&](NoteEvent& event) { copy_fields({}, event, columns); });
}

void paste(Pattern& pattern, std::uint32_t track, std::uint32_t line, const Clip& clip) {
    for_each_pasted(pattern, track, line, clip, [&](const NoteEvent& from, NoteEvent& to) {
        copy_fields(from, to, clip.columns);
    });
}

void paste_and_mix(Pattern& pattern, std::uint32_t track, std::uint32_t line, const Clip& clip) {
    for_each_pasted(pattern, track, line, clip, [](const NoteEvent& from, NoteEvent& to) {
        if (to.note == 0 && to.velocity == 0 && to.module == 0) {
            to.note = from.note;
            to.velocity = from.velocity;
            to.module = from.module;
        }
        // "Set pitch" uses the value too.
        if (!has_control(to) && to.value == 0 && to.note != NoteEvent::set_pitch) {
            to.controller = from.controller;
            to.effect = from.effect;
            to.value = from.value;
        }
    });
}

void insert_line(Pattern& pattern, std::uint32_t line, std::uint32_t track, std::uint32_t tracks) {
    if (line >= pattern.lines) {
        return;
    }
    const auto moved = copy_block(pattern, {track, line, tracks, pattern.lines - line - 1});
    paste(pattern, track, line + 1, moved);
    clear_block(pattern, {track, line, tracks, 1});
}

void delete_line(Pattern& pattern, std::uint32_t line, std::uint32_t track, std::uint32_t tracks) {
    if (line >= pattern.lines) {
        return;
    }
    const auto moved = copy_block(pattern, {track, line + 1, tracks, pattern.lines - line - 1});
    paste(pattern, track, line, moved);
    clear_block(pattern, {track, pattern.lines - 1, tracks, 1});
}

bool transpose_block(Pattern& pattern, const Block& block, std::int32_t semitones) {
    const std::int64_t change = semitones;
    bool fits = true;
    bool any = false;
    const auto pitch_after = [&](const NoteEvent& event) {
        return event.value - change * semitone_value;
    };
    for_each_cell(pattern, block, [&](const NoteEvent& event) {
        if (is_named_note(event)) {
            any = true;
            fits = fits && event.note + change >= 1 && event.note + change <= highest_note;
        } else if (event.note == NoteEvent::set_pitch) {
            any = true;
            fits = fits && pitch_after(event) >= 0 && pitch_after(event) <= lowest_pitch;
        }
    });
    if (!fits || !any) {
        return false;
    }
    for_each_cell(pattern, block, [&](NoteEvent& event) {
        if (is_named_note(event)) {
            event.note = static_cast<std::uint8_t>(event.note + change);
        } else if (event.note == NoteEvent::set_pitch) {
            event.value = static_cast<std::uint16_t>(pitch_after(event));
        }
    });
    return true;
}

void shift_block(Pattern& pattern, const Block& block, Columns columns, std::int64_t lines) {
    reorder(pattern, block, columns, [&](std::uint32_t line, std::uint32_t count) {
        const std::int64_t distance = lines % count;
        return static_cast<std::uint32_t>((std::int64_t{line} + count - distance) % count);
    });
}

void reverse_block(Pattern& pattern, const Block& block, Columns columns) {
    reorder(pattern, block, columns,
            [](std::uint32_t line, std::uint32_t count) { return count - 1 - line; });
}

bool place_evenly(Pattern& pattern, const Block& block) {
    const auto clip = copy_block(pattern, block);
    clear_block(pattern, block);
    bool any = false;
    for (std::uint32_t track = 0; track < clip.tracks; ++track) {
        std::vector<NoteEvent> events;
        for (std::uint32_t line = 0; line < clip.lines; ++line) {
            const auto& event = clip.events[std::size_t{line} * clip.tracks + track];
            if (event != NoteEvent{}) {
                events.push_back(event);
            }
        }
        any = any || !events.empty();
        for (std::size_t i = 0; i < events.size(); ++i) {
            const auto line = static_cast<std::uint32_t>(i * clip.lines / events.size());
            *cell(pattern, block.track + track, block.line + line) = events[i];
        }
    }
    return any;
}

bool replace_in_block(Pattern& pattern, const Block& block, Field field, std::uint32_t from,
                      std::uint32_t to) {
    bool any = false;
    for_each_cell(pattern, block, [&](NoteEvent& event) {
        if (from != to && event != NoteEvent{} && field_value(event, field) == from) {
            set_field(event, field, to);
            any = true;
        }
    });
    return any;
}

bool set_effect(Pattern& pattern, const Block& block, std::uint8_t effect, std::uint16_t value,
                bool only_notes) {
    bool any = false;
    for_each_cell(pattern, block, [&](NoteEvent& event) {
        // The value of "set pitch" is its pitch.
        if (event.note != NoteEvent::set_pitch && (!only_notes || is_named_note(event))) {
            event.effect = effect;
            event.value = value;
            any = true;
        }
    });
    return any;
}

bool interpolate(Pattern& pattern, const Block& block, Columns columns,
                 const Transition& transition) {
    complete(pattern);
    const auto part = inside(pattern, block);
    if (part.lines < 3) {
        return false;
    }
    bool any = false;
    Noise noise(transition);
    for (std::uint32_t track = part.track; track < part.track + part.tracks; ++track) {
        const auto first = pattern.event_at(track, part.line);
        const auto last = pattern.event_at(track, part.line + part.lines - 1);
        for (const auto field : fields) {
            if (!columns.contains(field) || !can_interpolate(first, last, field)) {
                continue;
            }
            any = true;
            const double from = field_value(first, field);
            const double to = field_value(last, field);
            // 0 means "nothing" everywhere but among the values.
            const double low = field == Field::value ? 0 : 1;
            const double high = field == Field::value ? std::max({from, to, double{controller_max}})
                                                      : field_limit(field);
            for (std::uint32_t line = 0; line < part.lines;
                 line += std::max(std::min(transition.step, part.lines), 1U)) {
                auto& event = pattern.events[index_of(pattern, track, part.line + line)];
                if (field == Field::value) {
                    event.controller = first.controller;
                    event.effect = first.effect;
                }
                if (event.module == 0 && (event.note == 0 || field == Field::note) &&
                    (field == Field::value || field == Field::note)) {
                    event.module = first.module;
                }
                const double x = position(transition, static_cast<double>(line) / (part.lines - 1));
                const double value = from + (to - from) * x + noise.next(noise_range(field));
                set_field(event, field, rounded(value, low, high));
            }
        }
    }
    return any;
}

bool apply_envelope(Pattern& pattern, const Block& block, Columns columns,
                    const Transition& transition, double start, double end) {
    complete(pattern);
    const auto part = inside(pattern, block);
    bool any = false;
    Noise noise(transition);
    for (std::uint32_t line = 0; line < part.lines;
         line += std::max(std::min(transition.step, part.lines), 1U)) {
        const double x =
            part.lines < 2 ? 0 : position(transition, static_cast<double>(line) / (part.lines - 1));
        const double factor = start + (end - start) * x;
        for (std::uint32_t track = part.track; track < part.track + part.tracks; ++track) {
            auto& event = pattern.events[index_of(pattern, track, part.line + line)];
            const bool has_note = is_named_note(event) || event.note == NoteEvent::set_pitch;
            if (columns.contains(Field::velocity) && (event.velocity != 0 || has_note)) {
                const double velocity =
                    (event.velocity != 0 ? event.velocity : highest_velocity) - 1;
                const double value = velocity * factor + noise.next(noise_range(Field::velocity));
                event.velocity =
                    static_cast<std::uint8_t>(rounded(value, 0, highest_velocity - 1) + 1);
                any = true;
            }
            if (columns.contains(Field::value) && has_control(event) &&
                event.note != NoteEvent::set_pitch) {
                const double value = event.value * factor + noise.next(noise_range(Field::value));
                event.value = static_cast<std::uint16_t>(
                    rounded(value, 0, std::max<double>(event.value, controller_max)));
                any = true;
            }
        }
    }
    return any;
}

bool write_control(Pattern& pattern, std::uint32_t track, std::uint32_t line, std::size_t module,
                   Control control) {
    auto* const event = cell(pattern, track, line);
    if (event == nullptr || control.number == 0 || module >= highest_module) {
        return false;
    }
    const auto stored = static_cast<std::uint16_t>(module + 1);
    if (event->effect != 0 || event->note == NoteEvent::set_pitch ||
        (event->note != 0 && event->module != stored)) {
        return false;
    }
    event->module = stored;
    event->controller = control.number;
    event->value = control.value;
    return true;
}

bool write_controls(Pattern& pattern, std::uint32_t track, std::uint32_t line, std::size_t module,
                    std::span<const Control> controls) {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> places;
    for (; line < pattern.lines && places.size() < controls.size(); ++line, track = 0) {
        for (; track < pattern.tracks && places.size() < controls.size(); ++track) {
            if (pattern.event_at(track, line) == NoteEvent{}) {
                places.emplace_back(track, line);
            }
        }
    }
    if (controls.empty() || places.size() < controls.size() || module >= highest_module ||
        std::ranges::any_of(controls, [](const auto& control) { return control.number == 0; })) {
        return false;
    }
    for (std::size_t i = 0; i < controls.size(); ++i) {
        write_control(pattern, places[i].first, places[i].second, module, controls[i]);
    }
    return true;
}

} // namespace tracker::core
