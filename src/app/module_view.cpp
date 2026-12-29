#include "app/views.h"
#include "app/widgets.h"
#include "core/links.h"
#include "editor/control_targets.h"
#include "editor/metamodule.h"
#include "editor/module_tools.h"
#include "editor/module_types.h"
#include "editor/vorbis_file.h"
#include "formats/file_io.h"
#include "formats/ogg_reader.h"
#include "formats/project_file.h"
#include "formats/xi_reader.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <random>
#include <string_view>
#include <type_traits>
#include <utility>

namespace tracker::app {

void ModuleView::draw(Session& session, Platform& platform, ImVec2 size) {
    if (ImGui::BeginChild("controllers panel", size, ImGuiChildFlags_Borders)) {
        if (has_header(size)) {
            begin_header(session, Panel::controllers, "Controllers");
            end_row();
        }
        take_focus(session, Panel::controllers);
        ImGui::BeginChild("controllers", {}, ImGuiChildFlags_NavFlattened);
        track_focus(session, Panel::controllers);
        const auto* module = session.selected_module();
        if (module == nullptr) {
            ImGui::TextUnformatted("No module is selected.");
        } else {
            ImGui::PushID(static_cast<int>(session.module));
            const auto slot = session.module;
            std::string name = module->name;
            if (edit_text("Name", name, ImGui::GetFontSize() * 14)) {
                session.edit(
                    "Rename the module",
                    [&](core::Project& next) { next.modules[slot]->name = name; },
                    std::format("module-name:{}", slot));
            }
            if (slot != 0) {
                for (const auto& [label, flag] : {std::pair{"Mute", core::Module::flag_mute},
                                                  std::pair{"Solo", core::Module::flag_solo},
                                                  std::pair{"Bypass", core::Module::flag_bypass}}) {
                    bool on = (module->flags & flag) != 0;
                    if (ImGui::Checkbox(label, &on)) {
                        session.edit(label, [&, flag = flag](core::Project& next) {
                            next.modules[slot]->flags ^= flag;
                        });
                    }
                    ImGui::SameLine();
                }
                text(module->type);
                // Undo could have removed it, but not in this frame.
                draw_adsr(session, *session.selected_module());
                draw_controllers(session, *session.selected_module());
            }
            if (module->type == editor::spectravoice_type) {
                draw_harmonics(session, *session.selected_module());
            } else if (module->type == editor::multictl_type) {
                draw_targets(session, *session.selected_module());
            } else if (module->type == core::metamodule::type) {
                draw_song_inside(session, platform, *session.selected_module());
            } else if (module->type == editor::sampler_type) {
                draw_samples(session, platform, *session.selected_module());
                draw_effect(session, platform, *session.selected_module());
                draw_instrument(session, *session.selected_module());
            } else if (module->type == editor::input_type) {
                ImGui::PushTextWrapPos(0.0F);
                ImGui::TextUnformatted(session.may_listen()
                                           ? "Where the sound comes from is set in the "
                                             "preferences, under Sound."
                                           : "Silent: choose a sound input in the preferences, "
                                             "under Sound.");
                ImGui::PopTextWrapPos();
            } else if (module->type == editor::vorbis_player_type) {
                draw_vorbis_file(session, platform, *session.selected_module());
            }
            draw_curves(session, *session.selected_module());
            ImGui::PopID();
        }
        ImGui::EndChild();
    }
    ImGui::EndChild();
}

const editor::ModuleType* ModuleView::type_of(Session& session, std::size_t slot) {
    const auto& module = *session.project().modules[slot];
    const auto* type = editor::find_module_type(module.type);
    const bool by_controllers = type != nullptr && editor::depends_on_controllers(*type);
    if (type == nullptr || !(type->descriptor->controllers_from_data || by_controllers)) {
        return type;
    }
    if (types_song_ != session.songs) {
        types_song_ = session.songs;
        types_.clear();
    }
    auto& known = types_[slot];
    const auto version = session.document().history().version();
    const auto* const controllers = by_controllers ? &module.controllers : &known.controllers;
    if (!known.type || known.type->descriptor != type->descriptor ||
        (known.version != version &&
         (known.data != module.data || known.controllers != *controllers))) {
        known.data = module.data;
        known.controllers = *controllers;
        known.type = editor::module_type_of(module);
    }
    known.version = version;
    return &*known.type;
}

ModuleView::BarUse ModuleView::draw_bar(Session& session, const Bar& bar, std::int32_t& value) {
    const auto& theme = session.theme;
    const auto& style = ImGui::GetStyle();
    const auto& io = ImGui::GetIO();
    const auto before = value;
    BarUse use;

    const float unit = ImGui::GetFontSize();
    const float height = ImGui::GetFrameHeight();
    const float space = ImGui::GetContentRegionAvail().x;
    const float arrows = 2 * (height + style.ItemInnerSpacing.x);
    const bool with_arrows = space > unit * 14 + arrows;
    const float width = std::max(space - (with_arrows ? arrows : 0.0F), unit * 2);

    // The bar and its texts lie below a widget that shows nothing itself.
    auto& list = *ImGui::GetWindowDrawList();
    const auto from = ImGui::GetCursorScreenPos();
    const ImVec2 to{from.x + width, from.y + height};
    list.AddRectFilled(from, to, theme.field, style.FrameRounding);
    const double range = static_cast<double>(bar.max) - bar.min;
    const auto part =
        range > 0 ? static_cast<float>(std::clamp((value - bar.min) / range, 0.0, 1.0)) : 0.0F;
    if (part > 0.0F) {
        list.AddRectFilled(from, {from.x + width * part, to.y}, bar.color, style.FrameRounding);
    }
    const auto id = ImGui::GetID("##value");
    if (typing_ != id) {
        const float y = from.y + style.FramePadding.y;
        const auto width_of = [](const std::string& shown) {
            return ImGui::CalcTextSize(shown.data(), shown.data() + shown.size()).x;
        };
        float left = from.x + style.FramePadding.x;
        float right = to.x - style.FramePadding.x;
        if (!bar.number.empty()) {
            draw_text(list, {left, y}, theme.value, bar.number, right - left);
            left += unit * 1.7F;
        }
        // The number for patterns goes first if there isn't enough room.
        const float value_width = width_of(bar.value);
        const float hex_width = ImGui::CalcTextSize("0000").x + unit * 0.7F;
        if (!bar.hex.empty() && right - left > value_width + hex_width + unit * 4) {
            draw_text(list, {right - width_of(bar.hex), y}, theme.value, bar.hex, hex_width);
            right -= hex_width;
        }
        const float value_left = std::max(right - value_width, left);
        draw_text(list, {value_left, y}, theme.text, bar.value, right - value_left);
        draw_text(list, {left, y}, theme.text, bar.name, value_left - left - unit * 0.5F);
    }

    for (const auto color : {ImGuiCol_FrameBg, ImGuiCol_SliderGrab, ImGuiCol_SliderGrabActive}) {
        ImGui::PushStyleColor(color, IM_COL32_BLACK_TRANS);
    }
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, theme.hover);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, theme.hover);
    ImGui::SetNextItemWidth(width);
    if (bar.choices.empty()) {
        // It has a text of its own only while a number is typed.
        constexpr const char* no_text = "";
        use.changed = ImGui::SliderInt("##value", &value, bar.min, bar.max, no_text,
                                       ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemActive() && io.WantTextInput) {
            typing_ = id;
        } else if (typing_ == id) {
            typing_ = 0;
        }
    } else {
        auto index = value - bar.min;
        use.changed = choose("##value", index, bar.choices, false);
        value = index + bar.min;
    }
    ImGui::PopStyleColor(5);
    if (ImGui::IsItemDeactivated()) {
        session.document().history().end_merge();
    }
    use.pressed = ImGui::IsItemActivated() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    use.menu = ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right);
    use.current = use.menu || ImGui::IsItemFocused() || ImGui::IsItemActive();

    if (with_arrows) {
        // The keyboard changes values with the arrow keys, so it can pass over these.
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
        for (const int step : {-1, 1}) {
            ImGui::SameLine(0.0F, style.ItemInnerSpacing.x);
            if (ImGui::ArrowButton(step < 0 ? "##less" : "##more",
                                   step < 0 ? ImGuiDir_Left : ImGuiDir_Right)) {
                value = std::clamp(value + step, bar.min, bar.max);
                use.changed = use.changed || value != before;
            }
            use.current = use.current || ImGui::IsItemActive();
            if (ImGui::IsItemDeactivated()) {
                session.document().history().end_merge();
            }
        }
        ImGui::PopItemFlag();
        ImGui::PopItemFlag();
    }
    return use;
}

void ModuleView::change(Session& session, std::size_t index, std::int32_t value, bool to_pattern) {
    const auto slot = session.module;
    const auto* const type = type_of(session, slot);
    if (type == nullptr || index >= type->controllers.size()) {
        return;
    }
    const auto& info = type->controllers[index];
    const auto line = session.write_line();
    std::string problem;
    session.edit(
        // Names that come from a file stay out of the menu.
        info.id.starts_with("user_") ? "Change a controller" : std::format("Change {}", info.name),
        [&](core::Project& next) {
            editor::set_controller(*next.modules[slot], *type, info, value);
            if (!to_pattern) {
                return;
            }
            auto* const pattern = core::pattern_for_slot(next, session.pattern_slot);
            if (info.sunvox_number == 0) {
                problem = "Patterns can't change this setting";
            } else if (pattern == nullptr) {
                problem = "There is no pattern to write to";
            } else if (!core::write_control(
                           *pattern, session.cursor.track, line, slot,
                           {info.sunvox_number, editor::pattern_value(info, value)})) {
                problem = "The cell at the cursor has a note or an effect that would change";
            }
        },
        std::format("controller:{}:{}", slot, index));
    session.record_change(info, value);
    if (to_pattern) {
        session.message = problem;
    }
}

std::int32_t ModuleView::shown_value(const Session& session, const core::Module& module,
                                     const modules::ControllerInfo& info) {
    const auto moved = session.midi_value(session.module, info.sunvox_number);
    return moved && editor::takes_midi(info) ? info.from_automation(*moved)
                                             : editor::controller_value(module, info);
}

ModuleView::Bar ModuleView::controller_bar(const modules::ControllerInfo& info, std::int32_t value,
                                           std::span<const std::string> names, ImU32 color) {
    const auto shown = value - info.zero;
    Bar bar{
        .name = std::string(info.name),
        .min = info.min - info.zero,
        .max = info.max - info.zero,
        .color = color,
        .choices = names,
    };
    if (!names.empty()) {
        bar.value = names[static_cast<std::size_t>(value - info.min)];
    } else if (info.unit.empty() || info.unit.find('/') != std::string_view::npos) {
        bar.value = std::format("{}", shown);
    } else {
        bar.value = std::format("{} {}", shown, info.unit);
    }
    return bar;
}

void ModuleView::draw_controllers(Session& session, const core::Module& module) {
    const auto slot = session.module;
    const auto* type = type_of(session, slot);
    if (type == nullptr) {
        ImGui::TextWrapped("This type of module can't be played yet. It stays silent, and is saved "
                           "with everything that belongs to it.");
        return;
    }
    if (controller_module_ != slot || controller_song_ != session.songs) {
        controller_module_ = 0;
        type_value_ = false;
    }
    const auto& io = ImGui::GetIO();
    const auto& colors = session.theme.controller_groups;
    const auto groups = editor::controller_groups(type->controllers);
    for (std::size_t i = 0; i < type->controllers.size(); ++i) {
        const auto& info = type->controllers[i];
        if (!editor::is_listed(info)) {
            continue;
        }
        ImGui::PushID(static_cast<int>(i));
        const auto value = shown_value(session, module, info);
        const auto names = value_names(info);
        auto shown = value - info.zero;
        auto bar = controller_bar(info, value, names, colors[groups[i] % colors.size()]);
        if (info.sunvox_number != 0) {
            bar.number = std::format("{:02X}", info.sunvox_number);
            bar.hex = std::format("{:04X}", editor::pattern_value(info, value));
            if (const auto* const midi = editor::midi_control(module, info.sunvox_number)) {
                bar.name += std::format(" (MIDI {})", midi->number);
            }
            for (std::size_t n = 0; n < module.inputs.size(); ++n) {
                if (core::link_target(module, n) == info.sunvox_number &&
                    session.project().has_module(module.inputs[n])) {
                    bar.name += std::format(" (from {:02X})", module.inputs[n]);
                }
            }
        }
        if (type_value_ && controller_ == i) {
            type_value_ = false;
            ImGui::SetKeyboardFocusHere();
        }
        const auto use = draw_bar(session, bar, shown);
        if (use.current) {
            controller_ = i;
            controller_module_ = slot;
            controller_song_ = session.songs;
        }
        if (use.menu) {
            session.open_menu_here(Panel::controllers);
        }
        // The keyboard has the menu for this: there, Shift changes values faster.
        const bool to_pattern = io.KeyShift && (use.pressed || (use.changed && io.MouseDown[0]) ||
                                                (use.changed && io.MouseReleased[0]));
        if (use.changed || to_pattern) {
            change(session, i, shown + info.zero, to_pattern);
        }
        ImGui::PopID();
    }
    ImGui::SeparatorText("Tuning");
    auto relative = module.relative_note;
    auto finetune = module.finetune;
    const auto tune = [&](const char* name, std::int32_t& value, std::int32_t limit,
                          const char* unit) {
        ImGui::PushID(name);
        const Bar bar{
            .name = name,
            .value = std::format("{} {}", value, unit),
            .min = -limit,
            .max = limit,
            .color = colors[0],
        };
        const bool changed = draw_bar(session, bar, value).changed;
        ImGui::PopID();
        return changed;
    };
    bool tuned = tune("Relative note", relative, 60, "semitones");
    tuned |= tune("Finetune", finetune, 256, "/ 256");
    if (tuned) {
        session.edit(
            "Tune the module",
            [&](core::Project& next) {
                next.modules[slot]->relative_note = relative;
                next.modules[slot]->finetune = finetune;
            },
            std::format("tuning:{}", slot));
    }
}

const modules::ControllerInfo* ModuleView::current_controller(Session& session) {
    if (controller_module_ == 0 || controller_module_ != session.module ||
        controller_song_ != session.songs || session.selected_module() == nullptr) {
        return nullptr;
    }
    const auto* const type = type_of(session, session.module);
    return type == nullptr || controller_ >= type->controllers.size()
               ? nullptr
               : &type->controllers[controller_];
}

void ModuleView::draw_midi(Session& session) {
    const auto* const info = current_controller(session);
    if (info == nullptr || !editor::takes_midi(*info)) {
        ImGui::TextUnformatted("The controller is gone.");
        return;
    }
    const auto slot = session.module;
    const auto& module = *session.selected_module();
    const auto number = info->sunvox_number;
    text(std::format("{}: {}", module.name, info->name));
    const auto* const known = editor::midi_control(module, number);
    const auto assigned = known == nullptr ? std::nullopt : std::optional(*known);
    auto wanted = assigned;
    ImGui::TextUnformatted("Move a controller of your MIDI device, or choose one here.");

    const auto heard = std::exchange(session.heard_control, std::nullopt);
    // One that fits already changes nothing, so that "all channels" stays.
    if (heard && !(assigned && assigned->number == heard->number &&
                   (assigned->channel == 0 || assigned->channel == heard->channel))) {
        if (wanted) { // The range stays.
            wanted->channel = heard->channel;
            wanted->number = heard->number;
        } else {
            wanted = editor::make_midi_control(*info, heard->channel, heard->number);
        }
    }
    bool on = wanted.has_value();
    if (ImGui::Checkbox("Changed by MIDI", &on)) {
        constexpr std::uint8_t modulation_wheel = 1;
        wanted = on ? std::optional(editor::make_midi_control(*info, 0, modulation_wheel))
                    : std::nullopt;
    }
    if (wanted) {
        const float width = ImGui::GetFontSize() * 14;
        const auto slider = [&](const char* label, std::int32_t value, std::int32_t min,
                                std::int32_t max, const char* format = "%d") {
            ImGui::SetNextItemWidth(width);
            ImGui::SliderInt(label, &value, min, max, format, ImGuiSliderFlags_AlwaysClamp);
            if (ImGui::IsItemDeactivated()) {
                session.document().history().end_merge();
            }
            return value;
        };
        wanted->channel = static_cast<std::uint8_t>(slider("Channel", wanted->channel, 0,
                                                           core::MidiControl::channels,
                                                           wanted->channel == 0 ? "all" : "%d"));
        wanted->number = static_cast<std::uint8_t>(
            slider("MIDI controller", wanted->number, 0, core::MidiControl::highest_number));
        // Only a changed end is written, since several values in patterns can mean the same.
        const auto end = [&](const char* label, std::uint16_t& value) {
            const auto before = info->from_automation(value);
            const auto after =
                slider(label, before - info->zero, info->min - info->zero, info->max - info->zero) +
                info->zero;
            if (after != before) {
                value = editor::pattern_value(*info, after);
            }
        };
        end("From", wanted->first);
        end("To", wanted->last);
    }
    if (wanted != assigned) {
        session.edit(
            wanted ? "Assign a MIDI controller" : "Remove the MIDI controller",
            [&](core::Project& next) {
                auto& target = *next.modules[slot];
                return wanted ? editor::set_midi_control(target, *wanted)
                              : editor::remove_midi_control(target, number);
            },
            std::format("midi:{}:{}", slot, number));
    }
}

void ModuleView::draw_menu(Session& session) {
    const auto* const current = current_controller(session);
    if (current == nullptr) {
        return;
    }
    const auto& info = *current;
    const auto value = editor::controller_value(*session.selected_module(), info);
    ImGui::PushStyleColor(ImGuiCol_Text, session.theme.dim);
    text(std::string(info.name));
    ImGui::PopStyleColor();
    std::optional<std::int32_t> wanted;
    bool to_pattern = false;
    if (ImGui::MenuItem("Type a value", nullptr, false, value_names(info).empty())) {
        type_value_ = true;
        session.focus_request = Panel::controllers;
    }
    if (ImGui::MenuItem("Reset", nullptr, false, value != info.initial)) {
        wanted = info.initial;
    }
    if (ImGui::MenuItem("Randomize")) {
        std::mt19937 random(session.random_seed++);
        wanted = std::uniform_int_distribution<std::int32_t>(info.min, info.max)(random);
    }
    if (ImGui::MenuItem("Write to the pattern", nullptr, false, info.sunvox_number != 0)) {
        wanted = value;
        to_pattern = true;
    }
    if (ImGui::MenuItem("MIDI controller...", nullptr, false, editor::takes_midi(info))) {
        session.heard_control.reset();
        session.show_midi = true;
    }
    draw_movers(session, info);
    ImGui::Separator();
    if (wanted) {
        session.document().history().end_merge();
        change(session, controller_, *wanted, to_pattern);
        session.document().history().end_merge();
    }
}

void ModuleView::draw_movers(Session& session, const modules::ControllerInfo& info) {
    const auto& modules = session.project().modules;
    std::vector<std::size_t> senders;
    for (std::size_t slot = 0; slot < modules.size(); ++slot) {
        if (slot != session.module && modules[slot] && editor::sends_values(*modules[slot])) {
            senders.push_back(slot);
        }
    }
    if (!ImGui::BeginMenu("Moved by", !senders.empty() && editor::takes_link(info))) {
        return;
    }
    const std::int32_t number = info.sunvox_number;
    std::optional<std::size_t> chosen;
    for (const auto slot : senders) {
        // Names come from files, so they aren't labels.
        ImGui::PushID(static_cast<int>(slot));
        if (ImGui::Selectable("##module",
                              core::connected(session.project(), slot, session.module, number))) {
            chosen = slot;
        }
        ImGui::SameLine(0.0F, 0.0F);
        text(std::format("{:02X} {}", slot, modules[slot]->name));
        ImGui::PopID();
    }
    ImGui::EndMenu();
    if (chosen) {
        toggle_controller_link(session, *chosen, session.module, number);
    }
}

void ModuleView::draw_targets(Session& session, const core::Module& module) {
    ImGui::SeparatorText("Controllers to change");
    const auto& modules = session.project().modules;
    std::vector<core::OutputLink> links;
    for (const auto& link : core::output_links(session.project())) {
        if (link.from == session.module) {
            links.push_back(link);
        }
    }
    if (links.empty()) {
        ImGui::TextWrapped("Link this module to others first. Each can have one of its controllers "
                           "changed.");
        return;
    }
    if (!ImGui::BeginTable("targets", 4, ImGuiTableFlags_SizingStretchSame)) {
        return;
    }
    ImGui::TableSetupColumn("Module");
    ImGui::TableSetupColumn("Controller");
    ImGui::TableSetupColumn("From");
    ImGui::TableSetupColumn("To");
    ImGui::TableHeadersRow();
    const auto targets = editor::read_targets(module);
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const auto link = std::ranges::find(links, targets[i].port, &core::OutputLink::port);
        if (link == links.end()) {
            continue;
        }
        auto target = targets[i];
        const auto& receiver = *modules[link->to];
        ImGui::PushID(static_cast<int>(i));
        ImGui::TableNextColumn();
        text(receiver.name);

        // A link to a controller says already which one.
        const bool fixed = link->target != 0;
        if (fixed) {
            if (i > 0 && targets[i - 1].port == targets[i].port) {
                ImGui::TableNextColumn();
                ImGui::TextUnformatted("not used");
                ImGui::TableNextColumn();
                ImGui::TableNextColumn();
                ImGui::PopID();
                continue;
            }
            target.controller = link->target;
        }

        // The first choice is none. Numbers that the module doesn't have are shown as they are.
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-1);
        bool changed = false;
        const auto* type = type_of(session, link->to);
        std::string current =
            target.controller == 0 ? "none" : std::format("{:02X}", target.controller);
        std::vector<std::pair<std::int32_t, std::string>> names{{0, "none"}};
        if (type != nullptr) {
            for (const auto& info : type->controllers) {
                if (info.sunvox_number != 0) {
                    names.emplace_back(info.sunvox_number,
                                       std::format("{:02X} {}", info.sunvox_number, info.name));
                    if (info.sunvox_number == target.controller) {
                        current = names.back().second;
                    }
                }
            }
        }
        ImGui::BeginDisabled(fixed);
        if (ImGui::BeginCombo("##controller", current.c_str())) {
            for (const auto& [number, name] : names) {
                const bool selected = number == target.controller;
                if (ImGui::Selectable(name.c_str(), selected) && !selected) {
                    target.controller = number;
                    changed = true;
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        const auto slider = [&](const char* id, std::int32_t& value) {
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-1);
            changed |= ImGui::SliderInt(id, &value, 0, modules::automation_max, "%d",
                                        ImGuiSliderFlags_AlwaysClamp);
            if (ImGui::IsItemDeactivated()) {
                session.document().history().end_merge();
            }
        };
        slider("##min", target.min);
        slider("##max", target.max);
        ImGui::PopID();
        if (changed) {
            if (fixed) {
                target.controller = targets[i].controller; // It counts again without the link.
            }
            const auto slot = session.module;
            session.edit(
                "Change what the MultiCtl controls",
                [&](core::Project& next) {
                    return editor::write_target(*next.modules[slot], i, target);
                },
                std::format("target:{}:{}", slot, i));
            break; // The project was replaced, and with it the list of links.
        }
    }
    ImGui::EndTable();
}

void ModuleView::load_song_inside(Session& session, std::size_t slot, const ChosenFile& chosen) {
    if (!chosen.error.empty()) {
        session.message = chosen.error;
        return;
    }
    if (chosen.path.empty() || !session.project().has_module(static_cast<std::int64_t>(slot)) ||
        session.project().modules[slot]->type != core::metamodule::type) {
        return; // The module may be gone by now.
    }
    auto file = formats::read_file(chosen.path);
    auto error = file.error;
    if (error.empty()) {
        session.edit("Load a song into the module", [&](core::Project& next) {
            error = editor::write_song_inside(*next.modules[slot], std::move(file.bytes));
            return error.empty();
        });
    }
    if (!error.empty()) {
        session.message = error;
    }
}

void ModuleView::draw_song_inside(Session& session, Platform& platform,
                                  const core::Module& module) {
    ImGui::SeparatorText("Song inside");
    const auto slot = session.module;
    if (ImGui::Button("Load a song...")) {
        platform.choose_file(FileKind::open_song, {},
                             [this, &session, slot, song = session.songs](const ChosenFile& file) {
                                 if (song == session.songs) { // Slots mean others by now.
                                     load_song_inside(session, slot, file);
                                 }
                             });
        return; // The module may have been replaced.
    }
    const auto version = session.document().history().version();
    if (!inside_ || inside_->song != session.songs || inside_->module != slot ||
        (inside_->version != version && inside_->data != module.data)) {
        inside_ = SongInside{
            session.songs, slot, version, module.data, editor::read_song_inside(module), {}};
        if (inside_->project) {
            for (const auto& inner : inside_->project->modules) {
                inside_->types.push_back(inner ? editor::module_type_of(*inner) : std::nullopt);
            }
        }
    }
    inside_->version = version;
    if (!inside_->project) {
        if (core::metamodule::find_song(module) != nullptr) {
            ImGui::TextUnformatted("The song can't be read.");
        } else if (ImGui::Button("Begin a new one")) {
            session.open_inside(slot);
        }
        return;
    }
    const auto& song = *inside_->project;
    ImGui::SameLine();
    if (ImGui::Button("Save it as...")) {
        platform.choose_file(FileKind::save_song, {}, [&session, song](const ChosenFile& file) {
            if (!file.error.empty() || file.path.empty()) {
                session.message = file.error;
                return;
            }
            auto path = file.path;
            if (path.extension().empty()) {
                path += ".tracker";
            }
            const auto written = formats::write_project(song);
            session.message =
                written.error.empty() ? formats::replace_file(path, written.bytes) : written.error;
        });
    }
    same_line_if(text_button_width("Open"));
    if (ImGui::Button("Open")) {
        session.open_inside(slot);
    }
    ImGui::SetItemTooltip("Shows the song in all panels, where it can be changed");

    ImGui::SeparatorText("Its controllers");
    auto controllers = editor::read_user_controllers(module);
    bool changed = false;
    std::string merge;
    if (!controllers.empty() &&
        ImGui::BeginTable("user controllers", 4, ImGuiTableFlags_SizingStretchSame)) {
        ImGui::TableSetupColumn("Name");
        ImGui::TableSetupColumn("Module");
        ImGui::TableSetupColumn("Controller");
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        std::optional<std::size_t> removed;
        for (std::size_t i = 0; i < controllers.size(); ++i) {
            auto& controller = controllers[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextColumn();
            if (edit_text("##name", controller.name, -1)) {
                changed = true;
                merge = std::format("user-controller-name:{}:{}", slot, i);
            }
            if (ImGui::IsItemDeactivated()) {
                session.document().history().end_merge();
            }

            ImGui::TableNextColumn();
            const auto name_of = [&](std::size_t inner) {
                return inner != 0 && song.has_module(static_cast<std::int64_t>(inner))
                           ? std::format("{:02X} {}", inner, song.modules[inner]->name)
                           : std::string("none");
            };
            // Names come from the song, so they are drawn over items without a label.
            const auto choice = [&](const std::string& name, bool selected) {
                const bool clicked = ImGui::Selectable("##choice", selected);
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
                ImGui::SameLine(0.0F, 0.0F);
                text(name);
                return clicked && !selected;
            };
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##module", name_of(controller.module).c_str())) {
                for (std::size_t inner = 0; inner < song.modules.size(); ++inner) {
                    if (inner != 0 && !song.modules[inner]) {
                        continue;
                    }
                    ImGui::PushID(static_cast<int>(inner));
                    if (choice(name_of(inner), inner == controller.module)) {
                        controller.module = static_cast<std::uint32_t>(inner);
                        controller.controller = 1;
                        changed = true;
                    }
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }

            ImGui::TableNextColumn();
            const auto* type =
                controller.module < inside_->types.size() && inside_->types[controller.module]
                    ? &*inside_->types[controller.module]
                    : nullptr;
            auto current = std::format("{:02X}", controller.controller);
            std::vector<std::pair<std::uint32_t, std::string>> names;
            if (type != nullptr) {
                for (const auto& info : type->controllers) {
                    if (info.sunvox_number != 0 && info.option.count == 0) {
                        names.emplace_back(info.sunvox_number,
                                           std::format("{:02X} {}", info.sunvox_number, info.name));
                        if (info.sunvox_number == controller.controller) {
                            current = names.back().second;
                        }
                    }
                }
            }
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##controller", current.c_str())) {
                for (const auto& [number, name] : names) {
                    ImGui::PushID(static_cast<int>(number));
                    if (choice(name, number == controller.controller)) {
                        controller.controller = number;
                        changed = true;
                    }
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            ImGui::TableNextColumn();
            if (ImGui::Button("Remove")) {
                removed = i;
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
        if (removed) {
            controllers.erase(controllers.begin() + static_cast<std::ptrdiff_t>(*removed));
            changed = true;
        }
    }
    if (controllers.size() < core::metamodule::max_user_controllers &&
        ImGui::Button("Add a controller")) {
        controllers.push_back({{}, song.has_module(1) ? 1U : 0U, 1});
        changed = true;
    }
    if (changed) {
        session.edit(
            "Change the module's controllers",
            [&](core::Project& next) {
                return editor::write_user_controllers(*next.modules[slot], controllers);
            },
            merge);
    }
}

void ModuleView::load_sound(Session& session, std::size_t slot, std::size_t number,
                            const ChosenFile& chosen) {
    if (!chosen.error.empty()) {
        session.message = chosen.error;
        return;
    }
    if (chosen.path.empty() || !session.project().has_module(static_cast<std::int64_t>(slot)) ||
        session.project().modules[slot]->type != editor::sampler_type) {
        return; // The module may be gone by now.
    }
    const auto file = formats::read_file(chosen.path);
    if (!file.error.empty()) {
        session.message = file.error;
        return;
    }
    if (formats::is_xi(file.bytes)) {
        const auto instrument = formats::read_xi(file.bytes);
        if (!instrument.value) {
            session.message = instrument.error;
        } else if (session.edit("Load an instrument", [&](core::Project& next) {
                       editor::write_instrument(*next.modules[slot], *instrument.value);
                       return true;
                   })) {
            sample_ = 0;
            from_ = to_ = 0;
            view_ = {};
            session.message = "The instrument has replaced all samples and envelopes";
        }
        return;
    }
    if (file.bytes.empty()) {
        session.message = "the file is empty";
        return;
    }
    if (!formats::is_known_sound(file.bytes)) {
        raw_ = RawSound{slot, number, session.songs, file.bytes};
        return;
    }
    auto sound = formats::read_sound(file.bytes);
    if (sound.value) {
        store_sound(session, slot, number, std::move(*sound.value));
    } else {
        session.message = sound.error;
    }
}

void ModuleView::store_sound(Session& session, std::size_t slot, std::size_t number,
                             formats::Sound sound) {
    const auto sample = editor::sample_from_sound(std::move(sound));
    if (session.edit("Load a sample", [&](core::Project& next) {
            return editor::write_sample(*next.modules[slot], number, sample);
        })) {
        sample_ = static_cast<std::int32_t>(number);
        from_ = to_ = 0;
        view_ = {};
    }
}

void ModuleView::draw_raw_sound(Session& session) {
    if (!raw_) {
        return;
    }
    if (raw_->song != session.songs || raw_->slot != session.module) {
        raw_.reset(); // The module isn't shown any more.
        return;
    }
    constexpr const char* name = "Load raw data";
    if (!raw_->open) {
        if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) {
            return;
        }
        ImGui::OpenPopup(name);
        raw_->open = true;
    }
    if (!begin_dialog(name)) {
        raw_.reset();
        return;
    }
    ImGui::TextUnformatted("The format of this file isn't known. How are its values stored?");
    const float width = ImGui::GetFontSize() * 9;
    auto& format = raw_format_;
    auto& encoding = format.encoding;
    static const std::array<std::string, 6> names{"8 bits",  "16 bits",         "24 bits",
                                                  "32 bits", "32 bits, floats", "64 bits, floats"};
    auto kind = static_cast<std::int32_t>(!encoding.is_float    ? encoding.bytes - 1
                                          : encoding.bytes == 4 ? 4
                                                                : 5);
    ImGui::SetNextItemWidth(width);
    if (choose("Values", kind, names)) {
        encoding.is_float = kind >= 4;
        encoding.bytes = kind == 5 ? 8 : kind == 4 ? 4 : static_cast<std::uint32_t>(kind) + 1;
    }
    ImGui::BeginDisabled(encoding.is_float);
    ImGui::Checkbox("Unsigned", &encoding.is_unsigned);
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Silence is in the middle of the range instead of at 0");
    ImGui::BeginDisabled(encoding.bytes == 1);
    ImGui::Checkbox("Highest byte first", &encoding.big_endian);
    ImGui::EndDisabled();
    const auto number = [&](const char* label, auto& value, std::int32_t min, std::int32_t max) {
        auto edited = static_cast<std::int32_t>(value);
        if (edit_number(label, edited, min, max, width)) {
            value = static_cast<std::remove_reference_t<decltype(value)>>(edited);
        }
    };
    number("Channels", format.channels, 1, formats::max_sound_channels);
    number("Frames per second", format.sample_rate, 1, formats::max_sound_rate);
    // Files have at most 1 GiB.
    number("Bytes to skip", format.skipped_bytes, 0, 1 << 30);
    const auto left = raw_->bytes.size() - std::min(format.skipped_bytes, raw_->bytes.size());
    const auto frames = left / (std::size_t{encoding.bytes} * format.channels);
    text(std::format("{} frames, {:.2f} seconds", frames,
                     static_cast<double>(frames) / format.sample_rate));
    ImGui::BeginDisabled(frames == 0);
    const bool load = dialog_button("Load", 1, false);
    ImGui::SetItemDefaultFocus();
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool cancel =
        dialog_button("Cancel", 2, true) || (cancelled() && !ImGui::IsAnyItemActive());
    if ((load && frames > 0) || cancel) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    if (load && frames > 0) {
        const auto raw = std::move(*raw_);
        raw_.reset();
        if (auto sound = formats::read_raw_sound(raw.bytes, format); sound.value) {
            store_sound(session, raw.slot, raw.number, std::move(*sound.value));
        } else {
            session.message = sound.error;
        }
    }
}

void ModuleView::draw_waveform(const Theme& theme, const editor::Sample& sample) {
    const auto origin = ImGui::GetCursorScreenPos();
    const ImVec2 area{std::max(ImGui::GetContentRegionAvail().x, 32.0F), ImGui::GetFontSize() * 7};
    const auto shown = editor::visible_frames(view_, sample.frames());
    const auto start = static_cast<double>(shown.first);
    const auto frames = static_cast<double>(shown.count());
    const auto columns = static_cast<std::size_t>(area.x);
    if (peaks_.size() != columns || peaks_range_ != shown) {
        peaks_range_ = shown;
        peaks_.assign(columns, {0.0F, 0.0F});
        for (std::size_t column = 0; column < columns; ++column) {
            const auto frame_of = [&](std::size_t place) {
                return shown.first + static_cast<std::size_t>(frames * static_cast<double>(place) /
                                                              static_cast<double>(columns));
            };
            const auto first = frame_of(column);
            const auto end = std::max(frame_of(column + 1), first + 1);
            auto& [low, high] = peaks_[column];
            for (std::size_t i = first * sample.channels;
                 i < std::min(end, sample.frames()) * sample.channels; ++i) {
                low = std::min(low, sample.values[i]);
                high = std::max(high, sample.values[i]);
            }
        }
    }
    // The keyboard has the fields and buttons below.
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::InvisibleButton("waveform", area);
    ImGui::PopItemFlag();
    const auto place_at = [&](float x) {
        return start + std::clamp(static_cast<double>(x - origin.x) / area.x, 0.0, 1.0) * frames;
    };
    const auto& io = ImGui::GetIO();
    if (ImGui::IsItemActive()) {
        const auto frame_at = [&](float x) {
            return static_cast<std::int32_t>(std::lround(place_at(x)));
        };
        const float pressed = io.MouseClickedPos[ImGuiMouseButton_Left].x;
        from_ = frame_at(std::min(pressed, io.MousePos.x));
        to_ = frame_at(std::max(pressed, io.MousePos.x));
    } else if (ImGui::IsItemHovered() && io.MouseWheel != 0.0F) {
        // Without these keys, the wheel scrolls the panel.
        if (io.KeyCtrl) {
            view_ = editor::zoom_view(view_, sample.frames(), std::exp2(io.MouseWheel / 2),
                                      place_at(io.MousePos.x));
        } else if (io.KeyShift) {
            view_ = editor::scroll_view(view_, sample.frames(), -io.MouseWheel * frames / 8);
        }
    }
    auto& list = *ImGui::GetWindowDrawList();
    const auto x_of = [&](double frame) {
        return origin.x +
               static_cast<float>(std::clamp((frame - start) / frames, 0.0, 1.0)) * area.x;
    };
    const float bottom = origin.y + area.y;
    list.AddRectFilled(origin, {origin.x + area.x, bottom}, theme.background);
    if (sample.info.loop != editor::LoopMode::off) {
        list.AddRectFilled(
            {x_of(sample.info.loop_start), origin.y},
            {x_of(static_cast<double>(sample.info.loop_start) + sample.info.loop_length), bottom},
            theme.playhead);
    }
    if (to_ > from_) {
        list.AddRectFilled({x_of(from_), origin.y}, {x_of(to_), bottom}, theme.selection);
    }
    const float middle = origin.y + area.y / 2;
    for (std::size_t column = 0; column < columns; ++column) {
        const auto [low, high] = peaks_[column];
        const float x = origin.x + static_cast<float>(column) + 0.5F;
        const auto y = [&](float value) {
            return middle - std::clamp(value, -1.0F, 1.0F) * area.y / 2;
        };
        list.AddLine({x, y(high) - 0.5F}, {x, y(low) + 0.5F}, theme.module);
    }
}

void ModuleView::draw_waveform_view(Session& session, std::size_t frames) {
    const bool selected = to_ > from_;
    const auto shown = editor::visible_frames(view_, frames);
    const bool all = shown.count() == frames;
    const auto zoom = [&](double factor) {
        // Around the selection, if some of it can be seen.
        const auto from = std::max(static_cast<std::size_t>(from_), shown.first);
        const auto to = std::min(static_cast<std::size_t>(to_), shown.end);
        const auto twice = selected && from < to ? from + to : shown.first + shown.end;
        view_ = editor::zoom_view(view_, frames, factor, static_cast<double>(twice) / 2);
    };
    ImGui::BeginDisabled(shown.count() <= editor::min_visible_frames);
    if (ImGui::Button("Zoom in")) {
        zoom(2.0);
    }
    ImGui::SetItemTooltip("Or turn the wheel over the picture while you hold Ctrl");
    ImGui::EndDisabled();
    same_line_if(ImGui::GetFontSize() * 5);
    ImGui::BeginDisabled(all);
    if (ImGui::Button("Zoom out")) {
        zoom(0.5);
    }
    ImGui::EndDisabled();
    same_line_if(ImGui::GetFontSize() * 7);
    ImGui::BeginDisabled(!selected);
    if (ImGui::Button("Show selection")) {
        view_ = editor::view_of({static_cast<std::size_t>(from_), static_cast<std::size_t>(to_)},
                                frames);
    }
    ImGui::EndDisabled();
    same_line_if(ImGui::GetFontSize() * 5);
    ImGui::BeginDisabled(all);
    if (ImGui::Button("Show all")) {
        view_ = {};
    }
    ImGui::EndDisabled();
    if (all) {
        return;
    }
    auto first = static_cast<std::int32_t>(shown.first);
    ImGui::PushID("view");
    if (draw_bar(session,
                 {.name = "Shown from",
                  .value = std::format("{} to {}", shown.first, shown.end),
                  .max = static_cast<std::int32_t>(frames - shown.count()),
                  .color = session.theme.controller_groups[0]},
                 first)
            .changed) {
        view_ = {static_cast<std::size_t>(first), shown.count()};
    }
    ImGui::PopID();
}

void ModuleView::draw_vorbis_file(Session& session, Platform& platform,
                                  const core::Module& module) {
    ImGui::SeparatorText("File");
    const auto slot = session.module;
    // Reads only the headers of its pages, so this is fast enough for every frame.
    if (const auto file = editor::vorbis_file(module); file.empty()) {
        ImGui::TextUnformatted("There is no sound here.");
    } else if (const auto info = formats::read_ogg_info(file)) {
        text(std::format("{:.1f} seconds, {} Hz, {}, {} KB", info->seconds, info->sample_rate,
                         info->channels == 1 ? "mono" : "stereo", (file.size() + 1023) / 1024));
    } else {
        ImGui::TextUnformatted("The file can't be read.");
    }
    if (ImGui::Button("Load an OGG file...")) {
        platform.choose_file(
            FileKind::open_ogg, {}, [&session, slot, song = session.songs](const ChosenFile& file) {
                if (!file.error.empty() || file.path.empty()) {
                    session.message = file.error;
                    return;
                }
                if (song != session.songs ||
                    !session.project().has_module(static_cast<std::int64_t>(slot))) {
                    return; // Slots mean others by now.
                }
                const auto contents = formats::read_file(file.path);
                auto error = contents.error;
                if (error.empty()) {
                    session.edit("Load an OGG file", [&](core::Project& next) {
                        error = editor::write_vorbis_file(*next.modules[slot], contents.bytes);
                        return error.empty();
                    });
                }
                if (!error.empty()) {
                    session.message = error;
                }
            });
    }
    ImGui::SetItemTooltip("The song keeps the whole file. Finetune and transpose are set so that "
                          "C-5 plays it at its own speed");
}

void ModuleView::draw_samples(Session& session, Platform& platform, const core::Module& module) {
    ImGui::SeparatorText("Samples");
    draw_raw_sound(session);
    const auto slot = session.module;
    const auto count = static_cast<std::int32_t>(editor::sample_count(module));
    const float unit = ImGui::GetFontSize();
    const auto load = [&](std::size_t number) {
        platform.choose_file(
            FileKind::open_sound, {},
            [this, &session, slot, number, song = session.songs](const ChosenFile& file) {
                if (song == session.songs) { // Slots mean others by now.
                    load_sound(session, slot, number, file);
                }
            });
    };
    if (count > 1) {
        ImGui::SetNextItemWidth(unit * 6);
        ImGui::InputInt("Sample", &sample_);
        ImGui::SameLine();
    }
    sample_ = std::clamp(sample_, 0, std::max(count - 1, 0));
    if (count > 0 && ImGui::Button("Replace...")) {
        load(static_cast<std::size_t>(sample_));
    }
    ImGui::SetItemTooltip(
        "Load a WAV, AIFF, FLAC, OGG or MP3 file in place of this sample. An XI file replaces the "
        "whole instrument");
    if (count > 0) {
        ImGui::SameLine();
    }
    if (ImGui::Button("Load a sound file...")) {
        load(static_cast<std::size_t>(count));
    }
    ImGui::SetItemTooltip("Add a WAV, AIFF, FLAC, OGG or MP3 file as a new sample, or load a "
                          "whole instrument from an XI file. Other files can be loaded as raw "
                          "data");
    const auto* const take = session.sound_take(slot);
    if (ImGui::Button(take != nullptr ? "End recording###record" : "Record###record")) {
        session.toggle_sound_recording();
    }
    ImGui::SetItemTooltip("Record the sound of the modules that are connected to this one, such as "
                          "an Input, in place of the first sample. The Sampler has to be connected "
                          "to the output, if only by way of others");
    if (take != nullptr) {
        ImGui::SameLine();
        ImGui::TextUnformatted(take->values.empty()
                                   ? "Waiting for sound"
                                   : std::format("{:.1f} seconds", take->seconds()).c_str());
    }
    if (count > 1) {
        ImGui::SameLine();
        if (ImGui::Button("Use for all notes")) {
            session.edit("Choose the sample", [&](core::Project& next) {
                return editor::use_for_all_notes(*next.modules[slot],
                                                 static_cast<std::size_t>(sample_));
            });
        }
    }

    const auto version = session.document().history().version();
    if (version != version_ || project_ != &session.project() || module_ != slot ||
        cached_sample_ != sample_) {
        if (song_ != session.songs || module_ != slot || cached_sample_ != sample_) {
            view_ = {};
        }
        song_ = session.songs;
        version_ = version;
        project_ = &session.project();
        module_ = slot;
        cached_sample_ = sample_;
        cache_ = editor::read_sample(*session.selected_module(), static_cast<std::size_t>(sample_));
        peaks_.clear();
    }
    if (!cache_) {
        ImGui::TextUnformatted("There is no sound here.");
        return;
    }
    const auto frames =
        static_cast<std::int32_t>(std::min<std::size_t>(cache_->frames(), 0x7FFFFFFF));
    from_ = std::clamp(from_, 0, frames);
    to_ = std::clamp(to_, 0, frames);
    draw_waveform(session.theme, *cache_);
    draw_waveform_view(session, static_cast<std::size_t>(frames));
    text(std::format("{} frames, {}, {}", frames, cache_->channels == 2 ? "stereo" : "mono",
                     cache_->format == editor::SampleFormat::float32
                         ? "float"
                         : (cache_->format == editor::SampleFormat::int16 ? "16 bits" : "8 bits")));
    // The selection can be typed too, so that no mouse is needed.
    ImGui::SetNextItemWidth(unit * 8);
    ImGui::InputInt("From", &from_, 1, 100);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(unit * 8);
    ImGui::InputInt("To", &to_, 1, 100);
    const bool selected = to_ > from_;
    const auto store = [&](const char* name, const editor::Sample& sample, std::string_view merge) {
        session.edit(
            name,
            [&](core::Project& next) {
                return editor::write_sample(*next.modules[slot],
                                            static_cast<std::size_t>(cached_sample_), sample);
            },
            merge);
    };
    using editor::SampleEdit;
    const auto button = [&](const char* label, SampleEdit kind, bool needs_selection) {
        ImGui::BeginDisabled(needs_selection && !selected);
        if (ImGui::Button(label)) {
            auto sample = *cache_;
            const auto first = selected ? static_cast<std::size_t>(from_) : 0;
            const auto end = selected ? static_cast<std::size_t>(to_) : sample.frames();
            if (editor::edit_sample(sample, kind, first, end)) {
                store(label, sample, {});
                if (kind == SampleEdit::crop || kind == SampleEdit::cut) {
                    from_ = to_ = 0;
                }
                if (kind == SampleEdit::crop) {
                    view_ = {};
                }
            }
        }
        ImGui::EndDisabled();
        same_line_if(unit * 5);
    };
    button("Crop", SampleEdit::crop, true);
    button("Cut", SampleEdit::cut, true);
    button("Silence", SampleEdit::silence, false);
    button("Reverse", SampleEdit::reverse, false);
    button("Normalize", SampleEdit::normalize, false);
    button("Fade in", SampleEdit::fade_in, false);
    button("Fade out", SampleEdit::fade_out, false);
    ImGui::NewLine();

    auto info = cache_->info;
    static const std::array<std::string, 3> loops{"off", "forward", "ping-pong"};
    const float width = ImGui::GetContentRegionAvail().x * 0.55F;
    auto loop = static_cast<std::int32_t>(info.loop);
    ImGui::SetNextItemWidth(width);
    if (choose("Loop", loop, loops)) {
        info.loop = static_cast<editor::LoopMode>(loop);
        if (selected) {
            info.loop_start = static_cast<std::uint32_t>(from_);
            info.loop_length = static_cast<std::uint32_t>(to_ - from_);
        } else if (info.loop_length == 0) {
            info.loop_start = 0;
            info.loop_length = static_cast<std::uint32_t>(frames);
        }
    }
    ImGui::SetItemTooltip("Loops the selection, or everything if nothing is selected");
    if (selected && info.loop != editor::LoopMode::off && ImGui::Button("Loop the selection")) {
        info.loop_start = static_cast<std::uint32_t>(from_);
        info.loop_length = static_cast<std::uint32_t>(to_ - from_);
    }
    const auto slider = [&](const char* label, std::int32_t& value, std::int32_t min,
                            std::int32_t max) {
        ImGui::SetNextItemWidth(width);
        ImGui::SliderInt(label, &value, min, max, "%d", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivated()) {
            session.document().history().end_merge();
        }
    };
    slider("Sample volume", info.volume, 0, 64);
    slider("Sample panning", info.panning, 0, 255);
    slider("Sample note", info.relative_note, -128, 127);
    slider("Sample finetune", info.finetune, -128, 127);
    if (info != cache_->info) {
        auto sample = *cache_;
        sample.info = info;
        store("Change the sample's settings", sample,
              std::format("sample-settings:{}:{}", slot, sample_));
    }
}

} // namespace tracker::app
