#include "app/views.h"
#include "app/widgets.h"
#include "modules/envelope.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace tracker::app {

using editor::AdsrHandle;
using editor::AdsrSetting;

void ModuleView::draw_adsr(Session& session, const core::Module& module) {
    const auto count = editor::adsr_count(module.type);
    const auto slot = session.module;
    const auto* const type = type_of(session, slot);
    if (count == 0 || type == nullptr) {
        return;
    }
    ImGui::PushID("adsr");
    ImGui::SeparatorText("Envelope");
    adsr_ = std::clamp(adsr_, 0, static_cast<std::int32_t>(count) - 1);
    if (count > 1) {
        // Shows the operator whose controller was used last, until another one is chosen here.
        if (controller_module_ == slot && controller_song_ == session.songs) {
            const std::pair used{slot, controller_};
            if (std::exchange(adsr_used_, used) != used) {
                if (const auto number = editor::adsr_of_controller(module.type, controller_)) {
                    adsr_ = static_cast<std::int32_t>(*number);
                }
            }
        }
        std::vector<std::string> names;
        for (std::size_t i = 0; i < count; ++i) {
            names.push_back(std::format("Operator {}", i + 1));
        }
        ImGui::SetNextItemWidth(-1);
        choose("##which", adsr_, names);
    }

    const auto number = static_cast<std::size_t>(adsr_);
    const auto info_of = [&](std::size_t setting) -> const modules::ControllerInfo& {
        return type->controllers[editor::adsr_controller(module.type, number, setting)];
    };
    editor::AdsrEnvelope envelope;
    for (std::size_t i = 0; i < editor::adsr_settings; ++i) {
        envelope.values[i] = shown_value(session, module, info_of(i));
    }
    const auto before = envelope;
    draw_adsr_picture(session, envelope);
    if (envelope != before) {
        session.edit(
            "Change an envelope",
            [&](core::Project& next) {
                for (std::size_t i = 0; i < editor::adsr_settings; ++i) {
                    if (envelope.values[i] != before.values[i]) {
                        editor::set_controller(*next.modules[slot], *type, info_of(i),
                                               envelope.values[i]);
                    }
                }
            },
            std::format("adsr:{}:{}", slot, number));
        for (std::size_t i = 0; i < editor::adsr_settings; ++i) {
            if (envelope.values[i] != before.values[i]) {
                session.record_change(info_of(i), envelope.values[i]);
            }
        }
    }
    ImGui::PopID();
}

void ModuleView::draw_adsr_picture(Session& session, editor::AdsrEnvelope& envelope) {
    const auto& theme = session.theme;
    const float unit = ImGui::GetFontSize();
    const auto origin = ImGui::GetCursorScreenPos();
    // Low, so that there is still room for controllers in a small panel.
    const ImVec2 area{std::max(ImGui::GetContentRegionAvail().x, 32.0F), unit * 5};
    const ImVec2 end{origin.x + area.x, origin.y + area.y};
    if (!grab_) { // With some space after the end, for longer times.
        constexpr float shortest = 50.0F;
        adsr_hold_ = editor::adsr_hold(envelope);
        adsr_shown_ =
            std::max(editor::adsr_times(envelope, adsr_hold_).release_end * 1.25F, shortest);
    }
    // Points at the edges can be seen whole.
    const float margin = unit * 0.4F;
    const float x_scale = (area.x - 2 * margin) / adsr_shown_;
    const float y_scale = area.y - 2 * margin;
    const auto place_of = [&](const editor::AdsrPoint& point) {
        return ImVec2{origin.x + margin + point.time * x_scale,
                      end.y - margin - point.level * y_scale};
    };

    // The keyboard has the controllers.
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::InvisibleButton("picture", area);
    ImGui::PopItemFlag();
    const auto mouse = ImGui::GetIO().MousePos;
    if (ImGui::IsItemActivated()) {
        // Where several are in one place, the last: its stage can grow from there.
        float nearest = unit * unit * 0.5F;
        for (const auto handle : editor::adsr_handles) {
            const auto place = place_of(editor::place_of_handle(envelope, adsr_hold_, handle));
            const float x = mouse.x - place.x;
            const float y = mouse.y - place.y;
            if (x * x + y * y <= nearest) {
                nearest = x * x + y * y;
                adsr_handle_ = handle;
                grab_ = ImVec2{x, y};
            }
        }
    } else if (ImGui::IsItemActive() && grab_) {
        // A click alone changes nothing, although places are rounded.
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            editor::move_handle(envelope, adsr_hold_, adsr_handle_,
                                {(mouse.x - grab_->x - origin.x - margin) / x_scale,
                                 (end.y - margin - mouse.y + grab_->y) / y_scale});
        }
        switch (adsr_handle_) {
        case AdsrHandle::attack:
            ImGui::SetTooltip("Attack: %d ms", envelope[AdsrSetting::attack]);
            break;
        case AdsrHandle::decay:
            ImGui::SetTooltip("Decay: %d ms\nSustain level: %d", envelope[AdsrSetting::decay],
                              envelope[AdsrSetting::sustain_level]);
            break;
        case AdsrHandle::release:
            ImGui::SetTooltip("Release: %d ms", envelope[AdsrSetting::release]);
            break;
        }
    } else if (!ImGui::IsItemActive()) {
        grab_.reset();
    }
    if (ImGui::IsItemDeactivated()) {
        session.document().history().end_merge();
    }
    if (ImGui::IsItemHovered() && !ImGui::IsItemActive()) {
        ImGui::SetTooltip("Drag the points for attack, decay with sustain level, and release.");
    }

    auto& list = *ImGui::GetWindowDrawList();
    list.PushClipRect(origin, end, true);
    list.AddRectFilled(origin, end, theme.background);
    for (int quarter = 0; quarter <= 4; ++quarter) {
        const float y = place_of({0.0F, static_cast<float>(quarter) / 4}).y;
        list.AddLine({origin.x, y}, {end.x, y}, theme.grid);
    }
    const auto times = editor::adsr_times(envelope, adsr_hold_);
    const auto sustain = envelope[AdsrSetting::sustain];
    if (sustain == modules::EnvelopeSettings::repeat) {
        list.AddRectFilled({place_of({}).x, origin.y},
                           {place_of({times.release_end, 0.0F}).x + 1, end.y}, theme.playhead);
    } else if (sustain == modules::EnvelopeSettings::hold) {
        const float x = place_of({times.hold_end, 0.0F}).x;
        list.AddLine({x, origin.y}, {x, end.y}, theme.playhead_line, 2.0F);
    }
    const auto line = editor::adsr_line(envelope, adsr_hold_);
    for (std::size_t i = 0; i + 1 < line.size(); ++i) {
        list.AddLine(place_of(line[i]), place_of(line[i + 1]), theme.module, 2.0F);
    }
    for (const auto handle : editor::adsr_handles) {
        const bool held = grab_ && adsr_handle_ == handle;
        list.AddCircleFilled(place_of(editor::place_of_handle(envelope, adsr_hold_, handle)),
                             unit * (held ? 0.35F : 0.25F), held ? theme.cursor : theme.module);
    }
    list.PopClipRect();
}

} // namespace tracker::app
