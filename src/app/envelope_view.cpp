#include "app/views.h"
#include "app/widgets.h"
#include "editor/notes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string>
#include <utility>

namespace tracker::app {

namespace {

std::string name_of_note(std::size_t note) {
    return editor::note_name(static_cast<std::uint8_t>(note + 1));
}

} // namespace

void ModuleView::draw_instrument(Session& session, const core::Module& module) {
    ImGui::PushID("instrument");
    if (editor::sample_count(module) > 0) {
        draw_note_samples(session, module);
    }
    draw_envelopes(session, *session.selected_module());

    ImGui::SeparatorText("All samples");
    static const std::array<std::string, 4> types{"sine", "ramp", "square", "off"};
    const auto slot = session.module;
    const auto& colors = session.theme.controller_groups;
    const auto before = editor::read_instrument_settings(*session.selected_module());
    auto settings = before;
    const auto bar = [&](const char* name, std::int32_t& value, std::int32_t min, std::int32_t max,
                         std::size_t group, std::string shown = {}) {
        ImGui::PushID(name);
        draw_bar(session,
                 {.name = name,
                  .value = shown.empty() ? std::format("{}", value) : std::move(shown),
                  .min = min,
                  .max = max,
                  .color = colors[group]},
                 value);
        ImGui::PopID();
    };
    constexpr std::int32_t at_once = 32768; // As much as a note has, in one tick.
    const auto ticks =
        settings.fadeout == 0 ? 0 : (at_once + settings.fadeout - 1) / settings.fadeout;
    bar("Fade-out", settings.fadeout, 0, at_once, 0,
        ticks == 0 ? std::string("off") : std::format("{} ({} ticks)", settings.fadeout, ticks));
    ImGui::PushID("vibrato");
    draw_bar(session,
             {.name = "Vibrato",
              .value = types[static_cast<std::size_t>(settings.vibrato_type)],
              .max = 3,
              .color = colors[1],
              .choices = types},
             settings.vibrato_type);
    ImGui::PopID();
    bar("Vibrato depth", settings.vibrato_depth, 0, 255, 1);
    bar("Vibrato rate", settings.vibrato_rate, 0, 255, 1);
    bar("Vibrato sweep", settings.vibrato_sweep, 0, 255, 1);
    bar("Volume", settings.volume, 0, 64, 2);
    bar("Note", settings.relative_note, -128, 127, 2,
        std::format("{} semitones", settings.relative_note));
    bar("Finetune", settings.finetune, -128, 127, 2, std::format("{} / 128", settings.finetune));
    if (settings != before) {
        session.edit(
            "Change the instrument",
            [&](core::Project& next) {
                editor::write_instrument_settings(*next.modules[slot], settings);
            },
            std::format("instrument:{}", slot));
    }
    ImGui::PopID();
}

void ModuleView::draw_note_samples(Session& session, const core::Module& module) {
    ImGui::SeparatorText("Samples by note");
    const auto& theme = session.theme;
    const auto samples = editor::samples_of_notes(module);
    const auto count = editor::sample_count(module);
    const float unit = ImGui::GetFontSize();
    const auto origin = ImGui::GetCursorScreenPos();
    const ImVec2 area{std::max(ImGui::GetContentRegionAvail().x, 32.0F), unit * 2};
    const ImVec2 end{origin.x + area.x, origin.y + area.y};
    const float width = area.x / static_cast<float>(samples.size());

    // The keyboard has the two bars below.
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::InvisibleButton("notes", area);
    ImGui::PopItemFlag();
    const auto note_at = [&](float x) {
        const float place = std::clamp((x - origin.x) / width, 0.0F, 1000.0F);
        return std::min(static_cast<std::size_t>(place), samples.size() - 1);
    };
    const auto& io = ImGui::GetIO();
    if (ImGui::IsItemActive()) {
        const auto from =
            static_cast<std::int32_t>(note_at(io.MouseClickedPos[ImGuiMouseButton_Left].x));
        const auto to = static_cast<std::int32_t>(note_at(io.MousePos.x));
        first_note_ = std::min(from, to);
        last_note_ = std::max(from, to);
    } else if (ImGui::IsItemHovered()) {
        const auto note = note_at(io.MousePos.x);
        const auto played = samples[note] < count ? std::format("sample {}", samples[note])
                                                  : std::string("nothing");
        ImGui::SetTooltip("%s: %s", name_of_note(note).c_str(), played.c_str());
    }

    auto& list = *ImGui::GetWindowDrawList();
    const auto left_of = [&](std::size_t note) {
        return origin.x + width * static_cast<float>(note);
    };
    list.AddRectFilled(origin, end, theme.background);
    for (std::size_t first = 0; first < samples.size();) {
        auto next = first + 1;
        while (next < samples.size() && samples[next] == samples[first]) {
            ++next;
        }
        if (samples[first] < count) {
            const auto color =
                theme.controller_groups[samples[first] % theme.controller_groups.size()];
            list.AddRectFilled({left_of(first), origin.y}, {left_of(next) - 1, end.y}, color);
            draw_text(list, {left_of(first) + unit * 0.2F, origin.y + unit * 0.5F}, theme.text,
                      std::format("{}", samples[first]), left_of(next) - left_of(first));
        }
        first = next;
    }
    for (std::size_t note = 12; note < samples.size(); note += 12) {
        list.AddLine({left_of(note), origin.y}, {left_of(note), end.y}, theme.grid);
    }
    list.AddRectFilled({left_of(static_cast<std::size_t>(first_note_)), origin.y},
                       {left_of(static_cast<std::size_t>(last_note_) + 1), end.y}, theme.selection);

    const auto bar = [&](const char* name, std::int32_t& note) {
        ImGui::PushID(name);
        const bool changed = draw_bar(session,
                                      {.name = name,
                                       .value = name_of_note(static_cast<std::size_t>(note)),
                                       .max = static_cast<std::int32_t>(samples.size()) - 1,
                                       .color = theme.controller_groups[0]},
                                      note)
                                 .changed;
        ImGui::PopID();
        return changed;
    };
    if (bar("From note", first_note_)) {
        last_note_ = std::max(first_note_, last_note_);
    }
    if (bar("To note", last_note_)) {
        first_note_ = std::min(first_note_, last_note_);
    }
    const auto label = std::format("Play sample {} there###assign", sample_);
    if (ImGui::Button(label.c_str())) {
        const auto slot = session.module;
        session.edit("Choose the sample", [&](core::Project& next) {
            return editor::use_for_notes(*next.modules[slot], static_cast<std::size_t>(sample_),
                                         static_cast<std::size_t>(first_note_),
                                         static_cast<std::size_t>(last_note_));
        });
    }
    ImGui::SetItemTooltip("Lets these notes play the sample that is chosen above");
}

bool ModuleView::draw_envelope(Session& session, editor::Envelope& envelope) {
    const auto& theme = session.theme;
    const float unit = ImGui::GetFontSize();
    const auto origin = ImGui::GetCursorScreenPos();
    const ImVec2 area{std::max(ImGui::GetContentRegionAvail().x, 32.0F), unit * 8};
    const ImVec2 end{origin.x + area.x, origin.y + area.y};
    const auto& points = envelope.points;
    if (!grab_) { // With some space after the last point, for others.
        envelope_ticks_ = std::max(points.back().tick + points.back().tick / 4, 32);
    }
    // Points at the edges can be seen whole.
    const float margin = unit * 0.4F;
    const float x_scale = (area.x - 2 * margin) / static_cast<float>(envelope_ticks_);
    const float y_scale = (area.y - 2 * margin) / static_cast<float>(envelope.top);
    const auto place_of = [&](const editor::EnvelopePoint& point) {
        return ImVec2{origin.x + margin + static_cast<float>(point.tick) * x_scale,
                      end.y - margin - static_cast<float>(point.level) * y_scale};
    };
    const auto point_at = [&](ImVec2 place) {
        const float tick = (place.x - origin.x - margin) / x_scale;
        const float level = (end.y - margin - place.y) / y_scale;
        return editor::EnvelopePoint{
            static_cast<std::int32_t>(
                std::lround(std::clamp(tick, 0.0F, static_cast<float>(envelope_ticks_)))),
            static_cast<std::int32_t>(
                std::lround(std::clamp(level, 0.0F, static_cast<float>(envelope.top))))};
    };

    // The keyboard has the bars and buttons below.
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::InvisibleButton("envelope", area);
    ImGui::PopItemFlag();
    const auto mouse = ImGui::GetIO().MousePos;
    bool other_points = false;
    if (ImGui::IsItemActivated()) {
        // The nearest point, if it is under the mouse.
        std::optional<std::size_t> hit;
        float nearest = unit * unit * 0.5F;
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto place = place_of(points[i]);
            const float x = place.x - mouse.x;
            const float y = place.y - mouse.y;
            if (x * x + y * y < nearest) {
                nearest = x * x + y * y;
                hit = i;
            }
        }
        const bool twice = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        if (hit && twice) {
            other_points = editor::remove_point(envelope, *hit);
            if (!other_points) {
                session.message = "An envelope needs two points";
            }
        } else if (hit) {
            envelope_point_ = static_cast<std::int32_t>(*hit);
            const auto place = place_of(points[*hit]);
            grab_ = ImVec2{mouse.x - place.x, mouse.y - place.y};
        } else if (twice) {
            if (const auto added = editor::insert_point(envelope, point_at(mouse))) {
                envelope_point_ = static_cast<std::int32_t>(*added);
                grab_ = ImVec2{};
                other_points = true;
            } else {
                session.message = "There is no room for another point";
            }
        }
    } else if (ImGui::IsItemActive() && grab_) {
        editor::move_point(envelope, static_cast<std::size_t>(envelope_point_),
                           point_at({mouse.x - grab_->x, mouse.y - grab_->y}));
    } else if (!ImGui::IsItemActive()) {
        grab_.reset();
    }
    if (ImGui::IsItemDeactivated()) {
        session.document().history().end_merge();
    }
    if (ImGui::IsItemHovered() && !ImGui::IsItemActive()) {
        ImGui::SetTooltip("Drag a point to move it.\nDouble-click to add or remove one.");
    }

    envelope_point_ = std::clamp(envelope_point_, 0, static_cast<std::int32_t>(points.size()) - 1);
    auto& list = *ImGui::GetWindowDrawList();
    list.PushClipRect(origin, end, true);
    list.AddRectFilled(origin, end, theme.background);
    for (int quarter = 0; quarter <= 4; ++quarter) {
        const float y = place_of({0, quarter * envelope.top / 4}).y;
        list.AddLine({origin.x, y}, {end.x, y}, theme.grid);
    }
    if (envelope.looped) {
        list.AddRectFilled({place_of(points[envelope.loop_start]).x, origin.y},
                           {place_of(points[envelope.loop_end]).x + 1, end.y}, theme.playhead);
    }
    if (envelope.sustained) {
        const float x = place_of(points[envelope.sustain]).x;
        list.AddLine({x, origin.y}, {x, end.y}, theme.playhead_line, 2.0F);
    }
    const auto color = envelope.on ? theme.module : theme.dim;
    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        list.AddLine(place_of(points[i]), place_of(points[i + 1]), color, 2.0F);
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        const bool selected = i == static_cast<std::size_t>(envelope_point_);
        list.AddCircleFilled(place_of(points[i]), unit * (selected ? 0.35F : 0.25F),
                             selected ? theme.cursor : color);
    }
    list.PopClipRect();
    return other_points;
}

void ModuleView::draw_envelopes(Session& session, const core::Module& module) {
    static const std::array<std::string, editor::envelope_kinds> names{
        "Volume envelope",   "Panning envelope",  "Pitch envelope",   "Effect envelope 1",
        "Effect envelope 2", "Effect envelope 3", "Effect envelope 4"};
    // Those for the effect are only there with one.
    const auto kinds = std::span(names).first(
        effect_ && effect_->effect ? names.size()
                                   : static_cast<std::size_t>(editor::EnvelopeKind::effect_1));
    const auto slot = session.module;
    const auto& colors = session.theme.controller_groups;
    const float unit = ImGui::GetFontSize();
    ImGui::SeparatorText("Envelopes");
    ImGui::PushID("envelopes");
    ImGui::SetNextItemWidth(-1);
    envelope_ = std::min(envelope_, static_cast<std::int32_t>(kinds.size()) - 1);
    choose("##which", envelope_, kinds);
    const auto kind = static_cast<editor::EnvelopeKind>(envelope_);
    const auto before = editor::read_envelope(module, kind);
    auto envelope = before;
    bool merge = true; // For what is dragged.
    for (const auto& [label, setting] : {std::pair{"On", &editor::Envelope::on},
                                         std::pair{"Sustain", &editor::Envelope::sustained},
                                         std::pair{"Loop", &editor::Envelope::looped}}) {
        if (setting != &editor::Envelope::on) {
            same_line_if(unit * 6);
        }
        merge &= !ImGui::Checkbox(label, &(envelope.*setting));
    }
    if (editor::is_for_effect(kind)) {
        merge &= !choose_effect_controller(envelope);
    }
    const auto percent = [&](const char* name, std::int32_t& value, std::int32_t max) {
        ImGui::PushID(name);
        draw_bar(
            session,
            {.name = name, .value = std::format("{} %", value), .max = max, .color = colors[2]},
            value);
        ImGui::PopID();
    };
    percent("Gain", envelope.gain, 255);
    percent("Velocity influence", envelope.velocity_influence, 100);
    merge &= !draw_envelope(session, envelope);

    // The same by keyboard.
    const auto count = static_cast<std::int32_t>(envelope.points.size());
    ImGui::PushID("point");
    auto shown = envelope_point_ + 1;
    draw_bar(session,
             {.name = "Point",
              .value = std::format("{} of {}", shown, count),
              .min = 1,
              .max = count,
              .color = colors[0]},
             shown);
    envelope_point_ = std::clamp(shown, 1, count) - 1;
    ImGui::PopID();
    const auto number = static_cast<std::size_t>(envelope_point_);
    auto point = envelope.points[number];
    const auto [first, last] = editor::point_range(envelope, number);
    ImGui::PushID("tick");
    draw_bar(session,
             {.name = "Tick",
              .value = std::format("{}", point.tick),
              .min = first,
              .max = last,
              .color = colors[1]},
             point.tick);
    ImGui::PopID();
    // Panning and pitch have their middle at half of the range.
    const bool pitch = kind == editor::EnvelopeKind::pitch;
    const std::int32_t zero = pitch || kind == editor::EnvelopeKind::panning ? envelope.top / 2 : 0;
    point.level -= zero;
    std::string level = std::format("{}", point.level);
    if (pitch) {
        level = std::format("{} semitones", point.level / 8.0); // 64 of them up and down.
    } else if (editor::is_for_effect(kind)) {
        level = effect_level(envelope, point.level);
    }
    ImGui::PushID("level");
    draw_bar(session,
             {.name = pitch       ? "Pitch"
                      : zero == 0 ? "Level"
                                  : "Panning",
              .value = std::move(level),
              .min = -zero,
              .max = envelope.top - zero,
              .color = colors[1]},
             point.level);
    ImGui::PopID();
    point.level += zero;
    if (point != envelope.points[number]) {
        editor::move_point(envelope, number, point);
    }

    if (ImGui::Button("Add a point")) {
        if (const auto added = editor::insert_point_after(envelope, number)) {
            envelope_point_ = static_cast<std::int32_t>(*added);
            merge = false;
        } else {
            session.message = "There is no room for another point";
        }
    }
    ImGui::SetItemTooltip("After the selected one");
    same_line_if(unit * 8);
    if (ImGui::Button("Remove the point")) {
        if (editor::remove_point(envelope, number)) {
            merge = false;
        } else {
            session.message = "An envelope needs two points";
        }
    }
    const auto selected = std::min(number, envelope.points.size() - 1);
    same_line_if(unit * 7);
    if (ImGui::Button("Sustain here")) {
        envelope.sustain = selected;
        envelope.sustained = true;
        merge = false;
    }
    ImGui::SetItemTooltip("A held note waits at the selected point");
    same_line_if(unit * 7);
    if (ImGui::Button("Loop from here")) {
        editor::set_loop_start(envelope, selected);
        envelope.looped = true;
        merge = false;
    }
    same_line_if(unit * 7);
    if (ImGui::Button("Loop to here")) {
        editor::set_loop_end(envelope, selected);
        envelope.looped = true;
        merge = false;
    }
    ImGui::PopID();

    if (envelope != before) {
        if (!merge) {
            session.document().history().end_merge();
        }
        session.edit(
            "Change an envelope",
            [&](core::Project& next) {
                return editor::write_envelope(*next.modules[slot], kind, envelope);
            },
            merge ? std::format("envelope:{}:{}", slot, envelope_) : std::string());
    }
}

} // namespace tracker::app
