#include "app/views.h"
#include "app/widgets.h"
#include "core/links.h"
#include "editor/make_metamodule.h"
#include "editor/module_tools.h"
#include "editor/module_types.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <numeric>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tracker::app {

namespace {

constexpr ImVec2 node_size{104.0F, 40.0F}; ///< In the song's units.
constexpr std::int32_t copy_step = 24;     ///< Between a module and its copy.
constexpr float min_zoom = 0.2F;
constexpr float min_node_zoom = 0.6F; ///< Modules don't get smaller than this.
constexpr float max_zoom = 4.0F;
constexpr std::int32_t farthest = core::EditLimits::position;
constexpr std::int32_t size_step = 32; ///< Of a module, in 256ths of the normal size.
constexpr std::array<const char*, core::module_picture_names.size()> picture_labels{
    "None", "Oscilloscope", "Points", "Bars", "Mirrored bars", "Stereo", "Spectrum"};

/// Size of a module compared with the normal one. Files can contain any number.
float relative_size(const core::Module& module) {
    return static_cast<float>(std::clamp(module.scale, core::EditLimits::smallest_module,
                                         core::EditLimits::largest_module)) /
           256.0F;
}

void add_point(ImDrawList& list, ImVec2 at, float unit, ImU32 color) {
    list.AddRectFilled({at.x - unit * 0.75F, at.y - unit * 0.75F},
                       {at.x + unit * 0.75F, at.y + unit * 0.75F}, color);
}

/// A line whose colour fades towards its end.
void add_fading_line(ImDrawList& list, ImVec2 from, ImVec2 to, ImU32 color, float width) {
    constexpr float faintest = 0.25F;
    const int first = list.VtxBuffer.Size;
    list.AddLine(from, to, color, width);
    const ImVec2 along{to.x - from.x, to.y - from.y};
    const float length = std::max(along.x * along.x + along.y * along.y, 1.0F);
    for (int i = first; i < list.VtxBuffer.Size; ++i) {
        auto& vertex = list.VtxBuffer[i];
        const float place =
            ((vertex.pos.x - from.x) * along.x + (vertex.pos.y - from.y) * along.y) / length;
        // The edges of the line are transparent already, and stay so.
        vertex.col = with_alpha(vertex.col, 1 - (1 - faintest) * std::clamp(place, 0.0F, 1.0F));
    }
}

ImU32 node_color(const Theme& theme, const core::Module& module) {
    if (module.color) {
        return IM_COL32(module.color->red, module.color->green, module.color->blue, 255);
    }
    if (module.type.empty()) {
        return theme.output;
    }
    const auto* type = editor::find_module_type(module.type);
    if (type == nullptr) {
        return theme.unknown_module; // Can't be played.
    }
    return type->descriptor->category == modules::Category::synth ? theme.synth
                                                                  : theme.other_module;
}

/// A step of the mouse wheel, or a key.
void resize(Session& session, const std::vector<std::size_t>& slots, bool larger) {
    session.edit(
        "Change the size of modules",
        [&](core::Project& next) {
            return core::resize_modules(next, slots, larger ? size_step : -size_step);
        },
        std::format("resize-modules:{}:{}", session.module, slots.size()));
}

/// Turns a flag on for all selected modules, or off if all have it.
void toggle_flag(Session& session, std::uint32_t flag, const char* name) {
    const auto& slots = session.modules().slots();
    session.edit(name, [&](core::Project& next) {
        const bool on = std::ranges::any_of(
            slots, [&](std::size_t slot) { return (next.modules[slot]->flags & flag) == 0; });
        for (const auto slot : slots) {
            auto& flags = next.modules[slot]->flags;
            flags = on ? flags | flag : flags & ~flag;
        }
    });
}

/// The first line of a menu that finds something by a part of its name. True if Enter was pressed
/// in it, which chooses the first one.
bool search_field(std::string& wanted) {
    if (ImGui::IsWindowAppearing()) {
        wanted.clear();
        ImGui::SetNavCursorVisible(true);
        ImGui::SetKeyboardFocusHere();
    }
    edit_text("##search", wanted, ImGui::GetFontSize() * 14);
    ImGui::SetItemTooltip("Type a part of the name. Enter takes the first one.");
    return ImGui::IsItemDeactivated() && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                                          ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
}

/// The name of a controller beside a link. Only the number, if it depends on the module's data:
/// reading that takes too long to do in every frame.
std::string target_name(const core::Module& module, std::int32_t number) {
    const auto* const type = editor::find_module_type(module.type);
    if (type != nullptr && !type->descriptor->controllers_from_data) {
        const auto info = std::ranges::find_if(type->controllers, [&](const auto& controller) {
            return controller.sunvox_number == number;
        });
        if (info != type->controllers.end()) {
            return std::string(info->name);
        }
    }
    return std::format("{:02X}", number);
}

std::int32_t moved(double position) {
    return static_cast<std::int32_t>(std::clamp(
        std::round(position), -static_cast<double>(farthest), static_cast<double>(farthest)));
}

} // namespace

void GraphView::draw_header(Session& session) {
    const float unit = ImGui::GetFontSize();
    begin_header(session, Panel::modules, "Modules");
    if (session.depth() > 0) {
        if (header_fits(text_button_width("Back"))) {
            if (ImGui::Button("Back")) {
                session.close_inside();
            }
            ImGui::SetItemTooltip("To the song outside");
        }
        if (const auto place = session.place(); header_fits(ImGui::CalcTextSize(place.c_str()).x)) {
            text(place);
        }
    }
    mode_button(session);
    if (link_from_ != nothing && link_by_keys_ && header_fits(unit * 18)) {
        ImGui::TextUnformatted("Choose the receiver: arrows, then Enter");
    } else if (header_fits(unit * 4)) {
        if (ImGui::Button("Add...")) {
            perform(session, Action::add_module);
        }
        ImGui::BeginDisabled(session.module == 0 || session.selected_module() == nullptr);
        if (header_fits(unit * 5)) {
            if (ImGui::Button("Connect")) {
                perform(session, Action::connect_module);
            }
            ImGui::SetItemTooltip("Then click the module that should receive the sound.\n"
                                  "Dragging from one to the other with Shift connects too.");
        }
        ImGui::EndDisabled();
        if (header_fits(unit * 9)) {
            ImGui::Checkbox("Drag to connect", &session.linking);
        }
        if (header_fits(unit * 5) && ImGui::Button("Show all")) {
            show_all();
        }
    }
    end_row();
}

void GraphView::draw(Session& session, ImVec2 size) {
    if (ImGui::BeginChild("modules panel", size, ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (has_header(size)) {
            draw_header(session);
        }
        if (open_add_menu_) {
            open_add_menu_ = false;
            ImGui::OpenPopup("add module");
        }
        if (open_find_menu_) {
            open_find_menu_ = false;
            ImGui::OpenPopup("find module");
        }
        draw_add_menu(session);
        if (open_target_menu_) {
            open_target_menu_ = false;
            ImGui::OpenPopup("choose controller");
        }
        draw_find_menu(session);
        draw_target_menu(session);
        take_focus(session, Panel::modules);
        ImGui::BeginChild("modules", {}, ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar |
                              ImGuiWindowFlags_NoScrollWithMouse);
        track_focus(session, Panel::modules);
        if (session.focused == Panel::modules && has_keys(session)) {
            handle_keys(session);
        }
        draw_canvas(session);
        ImGui::EndChild();
    }
    ImGui::EndChild();
}

void GraphView::add(Session& session, const editor::ModuleType& type) {
    std::optional<std::size_t> added;
    session.edit(std::format("Add {}", type.descriptor->name), [&](core::Project& next) {
        auto module = editor::make_module(type);
        // Where the user clicked, or beside the output. In any case below what is there already.
        const auto* output = next.has_module(0) ? &*next.modules[0] : nullptr;
        const auto& look = session.module_look;
        module.x = add_at_ ? moved(look.nearest(add_at_->x)) : (output ? output->x : 512) - 192;
        module.y = add_at_ ? moved(look.nearest(add_at_->y)) : (output ? output->y : 512);
        const auto occupied = [&](const auto& other) {
            return other && std::abs(static_cast<double>(other->x) - module.x) < node_size.x &&
                   std::abs(static_cast<double>(other->y) - module.y) < node_size.y + 8;
        };
        for (std::size_t i = 0; i <= next.modules.size() &&
                                std::any_of(next.modules.begin(), next.modules.end(), occupied);
             ++i) {
            module.y += 64;
        }
        added = core::add_module(next, std::move(module));
        return added.has_value() && (core::connect(next, *added, 0) || true);
    });
    if (added) {
        session.select_module(*added);
    }
    session.focus_request = Panel::modules;
}

void GraphView::draw_add_menu(Session& session) {
    if (!ImGui::BeginPopup("add module")) {
        return;
    }
    const bool chosen = search_field(wanted_);
    const editor::ModuleType* wanted = nullptr;
    const editor::ModuleType* first = nullptr;
    for (const auto category :
         {modules::Category::synth, modules::Category::effect, modules::Category::misc}) {
        bool titled = false;
        for (const auto& type : editor::module_types()) {
            if (type.descriptor->category != category ||
                !editor::contains_text(type.descriptor->name, wanted_)) {
                continue;
            }
            if (!titled) {
                titled = true;
                ImGui::SeparatorText(category == modules::Category::synth    ? "Instruments"
                                     : category == modules::Category::effect ? "Effects"
                                                                             : "Others");
            }
            first = first == nullptr ? &type : first;
            if (ImGui::MenuItem(std::string(type.descriptor->name).c_str())) {
                wanted = &type;
            }
        }
    }
    if (first == nullptr) {
        ImGui::TextUnformatted("There is no such module.");
    }
    if (chosen && first != nullptr) {
        wanted = first;
        ImGui::CloseCurrentPopup();
    }
    if (wanted != nullptr) {
        add(session, *wanted);
    }
    ImGui::EndPopup();
}

void GraphView::draw_find_menu(Session& session) {
    ImGui::SetNextWindowSizeConstraints(
        {0, 0}, {ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y * 0.6F});
    if (!ImGui::BeginPopup("find module")) {
        return;
    }
    const bool chosen = search_field(wanted_);
    std::optional<std::size_t> found;
    std::optional<std::size_t> first;
    const auto& modules = session.project().modules;
    for (std::size_t i = 0; i < modules.size(); ++i) {
        if (!modules[i]) {
            continue;
        }
        const auto name = std::format("{:02X} {}", i, modules[i]->name);
        if (!editor::contains_text(name, wanted_)) {
            continue;
        }
        first = first.value_or(i);
        // Names come from files, so they aren't labels.
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::Selectable("##module", i == session.module)) {
            found = i;
        }
        ImGui::SameLine(0.0F, 0.0F);
        text(name);
        ImGui::PopID();
    }
    if (!first) {
        ImGui::TextUnformatted("There is no such module.");
    }
    if (chosen && first) {
        found = first;
        ImGui::CloseCurrentPopup();
    }
    if (found) {
        session.select_module(*found);
        center_ = {static_cast<float>(modules[*found]->x), static_cast<float>(modules[*found]->y)};
        session.focus_request = Panel::modules;
    }
    ImGui::EndPopup();
}

void GraphView::toggle_link(Session& session, std::size_t from, std::size_t to) {
    if (from == to) {
        return;
    }
    if (core::connected(session.project(), from, to)) {
        session.edit("Disconnect",
                     [&](core::Project& next) { return core::disconnect(next, from, to); });
    } else if (!session.edit("Connect",
                             [&](core::Project& next) { return core::connect(next, from, to); })) {
        session.message = "These modules can't be connected: the sound would go in a circle. "
                          "Two Feedback modules in a row make that possible";
    }
}

void toggle_controller_link(Session& session, std::size_t from, std::size_t to,
                            std::int32_t controller) {
    if (core::connected(session.project(), from, to, controller)) {
        session.edit("Disconnect from a controller", [&](core::Project& next) {
            return core::disconnect(next, from, to, controller);
        });
    } else if (!session.edit("Connect to a controller", [&](core::Project& next) {
                   return core::connect(next, from, to, controller);
               })) {
        session.message = "This module can't move the controller: the link would close a circle";
    }
}

void GraphView::end_link(Session& session, std::size_t to) {
    if (!link_to_controller_) {
        toggle_link(session, link_from_, to);
        return;
    }
    link_to_controller_ = false;
    if (to == link_from_) {
        return;
    }
    target_ = {link_from_, to, session.songs, {}};
    const auto& module = *session.project().modules[to];
    if (const auto type = editor::module_type_of(module)) {
        for (const auto& info : type->controllers) {
            if (editor::takes_link(info)) {
                target_.controllers.emplace_back(
                    info.sunvox_number, std::format("{:02X} {}", info.sunvox_number, info.name));
            }
        }
    }
    if (target_.controllers.empty()) {
        session.message = "This module has no controllers that others can move";
        return;
    }
    std::ranges::sort(target_.controllers);
    open_target_menu_ = true;
}

void GraphView::draw_target_menu(Session& session) {
    ImGui::SetNextWindowSizeConstraints(
        {0, 0}, {ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y * 0.6F});
    if (!ImGui::BeginPopup("choose controller")) {
        return;
    }
    const auto& project = session.project();
    if (target_.song != session.songs ||
        !project.has_module(static_cast<std::int64_t>(target_.from)) ||
        !project.has_module(static_cast<std::int64_t>(target_.to))) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    text(std::format("{} moves a controller of {}", project.modules[target_.from]->name,
                     project.modules[target_.to]->name));
    const bool chosen = search_field(wanted_);
    std::optional<std::int32_t> found;
    std::optional<std::int32_t> first;
    for (const auto& [number, name] : target_.controllers) {
        if (!editor::contains_text(name, wanted_)) {
            continue;
        }
        first = first.value_or(number);
        // Names can come from files, so they aren't labels.
        ImGui::PushID(number);
        if (ImGui::Selectable("##controller",
                              core::connected(project, target_.from, target_.to, number))) {
            found = number;
        }
        ImGui::SameLine(0.0F, 0.0F);
        text(name);
        ImGui::PopID();
    }
    if (!first) {
        ImGui::TextUnformatted("There is no such controller.");
    }
    if (chosen && first) {
        found = first;
        ImGui::CloseCurrentPopup();
    }
    if (found) {
        toggle_controller_link(session, target_.from, target_.to, *found);
        session.focus_request = Panel::modules;
    }
    ImGui::EndPopup();
}

void GraphView::handle_keys(Session& session) {
    const auto mods = ImGui::GetIO().KeyMods;
    const auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, true); };
    if (pressed(ImGuiKey_Escape) &&
        (link_from_ != nothing || session.linking || session.modules().slots().size() > 1)) {
        if (link_from_ != nothing) {
            link_from_ = nothing;
        } else if (session.linking) {
            session.linking = false;
        } else {
            session.select_module(session.module);
        }
        session.used_key = ImGuiKey_Escape;
    }
    if (mods == ImGuiMod_None && ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
        session.used_key = ImGuiKey_Enter;
        if (link_from_ != nothing) {
            const auto from = link_from_;
            end_link(session, session.module);
            session.select_module(from);
            link_from_ = nothing;
        } else {
            session.focus_request = Panel::controllers;
        }
    }
    if (mods != ImGuiMod_None && mods != ImGuiMod_Shift && mods != ImGuiMod_Alt) {
        return;
    }
    const int dx = (pressed(ImGuiKey_RightArrow) ? 1 : 0) - (pressed(ImGuiKey_LeftArrow) ? 1 : 0);
    const int dy = (pressed(ImGuiKey_DownArrow) ? 1 : 0) - (pressed(ImGuiKey_UpArrow) ? 1 : 0);
    if (dx == 0 && dy == 0) {
        return;
    }
    session.used_key = dx > 0   ? ImGuiKey_RightArrow
                       : dx < 0 ? ImGuiKey_LeftArrow
                       : dy > 0 ? ImGuiKey_DownArrow
                                : ImGuiKey_UpArrow;
    if (mods != ImGuiMod_Alt) {
        go(session, dx, dy, mods == ImGuiMod_Shift);
        return;
    }
    if (session.selected_module() == nullptr) {
        return;
    }
    session.edit(
        "Move the modules",
        [&](core::Project& next) {
            // All keep their distance from the current one.
            const auto& module = *next.modules[session.module];
            const auto& look = session.module_look;
            return core::move_modules(next, session.modules().slots(), look.step(module.x, dx),
                                      look.step(module.y, dy));
        },
        "move-modules");
}

void GraphView::go(Session& session, int dx, int dy, bool add) const {
    const auto& project = session.project();
    const auto* selected = session.selected_module();
    if (selected == nullptr) {
        return;
    }
    double best = std::numeric_limits<double>::max();
    std::size_t target = session.module;
    for (std::size_t i = 0; i < project.modules.size(); ++i) {
        if (!visible(session, i) || i == session.module) {
            continue;
        }
        const double right = static_cast<double>(project.modules[i]->x) - selected->x;
        const double down = static_cast<double>(project.modules[i]->y) - selected->y;
        const double along = right * dx + down * dy;
        const double across = std::abs(right * dy) + std::abs(down * dx);
        if (along > 0.0 && along + across * 2 < best) {
            best = along + across * 2;
            target = i;
        }
    }
    if (add) {
        auto slots = session.modules().slots();
        slots.push_back(target);
        session.select_modules(std::move(slots), target);
    } else {
        session.select_module(target);
    }
}

void GraphView::fit(const Session& session, ImVec2 area) {
    constexpr float largest = std::numeric_limits<float>::max();
    ImVec2 low{largest, largest};
    ImVec2 high{-largest, -largest};
    float widest = 1.0F;
    for (const auto& module : session.project().modules) {
        if (module) {
            widest = std::max(widest, relative_size(*module));
            const auto x = static_cast<float>(module->x);
            const auto y = static_cast<float>(module->y);
            low = {std::min(low.x, x), std::min(low.y, y)};
            high = {std::max(high.x, x), std::max(high.y, y)};
        }
    }
    if (low.x > high.x) {
        return;
    }
    const float unit = ImGui::GetFontSize() / 13.0F;
    center_ = {(low.x + high.x) / 2, (low.y + high.y) / 2};
    // The space that a module takes doesn't shrink below a certain zoom.
    const float width = high.x - low.x;
    const float height = high.y - low.y;
    const ImVec2 margin{node_size.x * 1.3F * widest, node_size.y * 1.6F * widest};
    zoom_ = std::min(area.x / unit / (width + margin.x), area.y / unit / (height + margin.y));
    if (zoom_ < min_node_zoom) {
        zoom_ = std::min((area.x / unit - margin.x * min_node_zoom) / std::max(width, 1.0F),
                         (area.y / unit - margin.y * min_node_zoom) / std::max(height, 1.0F));
    }
    zoom_ = std::clamp(zoom_, min_zoom, 1.0F);
}

void GraphView::draw_canvas(Session& session) {
    const auto& theme = session.theme;
    const auto origin = ImGui::GetCursorScreenPos();
    const auto area = ImGui::GetContentRegionAvail();
    if (area.x < 1 || area.y < 1) {
        return;
    }
    if (song_ != session.songs) {
        song_ = session.songs;
        hidden_layers_ = 0;
        link_from_ = nothing;
        fit(session, area);
    }
    const auto& io = ImGui::GetIO();
    ImGui::InvisibleButton("canvas", area);
    const bool hovered = ImGui::IsItemHovered();
    const float unit = ImGui::GetFontSize() / 13.0F;
    const ImVec2 middle{origin.x + area.x / 2, origin.y + area.y / 2};
    const auto position_of = [&](const core::Module& module) {
        const float scale = zoom_ * unit;
        return ImVec2{middle.x + (static_cast<float>(module.x) - center_.x) * scale,
                      middle.y + (static_cast<float>(module.y) - center_.y) * scale};
    };
    const auto song_position = [&] {
        const float scale = zoom_ * unit;
        return ImVec2{center_.x + (io.MousePos.x - middle.x) / scale,
                      center_.y + (io.MousePos.y - middle.y) / scale};
    };
    if (hovered && io.MouseWheel != 0.0F && (io.KeyCtrl || io.KeyShift)) {
        std::vector<std::size_t> all(session.project().modules.size());
        std::iota(all.begin(), all.end(), std::size_t{0});
        resize(session, io.KeyCtrl ? session.modules().slots() : all, io.MouseWheel > 0);
    } else if (hovered && io.MouseWheel != 0.0F) {
        const auto before = song_position();
        zoom_ = std::clamp(zoom_ * std::exp2(io.MouseWheel / 4), min_zoom, max_zoom);
        const auto after = song_position();
        center_.x += before.x - after.x;
        center_.y += before.y - after.y;
    }
    const auto mouse = song_position();
    const float node_scale = std::max(zoom_, min_node_zoom) * unit;
    const auto half_of = [&](const core::Module& module) {
        const float scale = node_scale * relative_size(module) / 2;
        return ImVec2{node_size.x * scale, node_size.y * scale};
    };
    std::size_t under_mouse = nothing;
    {
        const auto& modules = session.project().modules;
        for (std::size_t i = 0; i < modules.size(); ++i) {
            if (!visible(session, i)) {
                continue;
            }
            const auto position = position_of(*modules[i]);
            const auto half = half_of(*modules[i]);
            if (std::fabs(io.MousePos.x - position.x) <= half.x &&
                std::fabs(io.MousePos.y - position.y) <= half.y) {
                under_mouse = i; // The last one is on top.
            }
        }
    }
    using Kind = CanvasDrag::Kind;
    const auto choose = [&](std::size_t slot) {
        if (session.modules().contains(slot)) {
            session.select_modules(session.modules().slots(), slot);
        } else {
            session.select_module(slot);
        }
    };
    if (ImGui::IsItemActivated()) {
        drag_ = {};
        if (link_from_ != nothing) {
            if (under_mouse != nothing) {
                end_link(session, under_mouse);
            }
            link_from_ = nothing;
        } else if (under_mouse == nothing) {
            drag_ = {session.navigating ? Kind::view : Kind::frame, false, 0, mouse};
        } else if (io.KeyCtrl) {
            session.toggle_module(under_mouse);
        } else {
            choose(under_mouse);
            if (io.KeyShift || session.linking) {
                link_from_ = under_mouse;
                link_by_keys_ = false;
                link_to_controller_ = false;
            } else {
                const auto& module = *session.project().modules[under_mouse];
                drag_ = {Kind::objects,
                         false,
                         under_mouse,
                         {mouse.x - static_cast<float>(module.x),
                          mouse.y - static_cast<float>(module.y)}};
            }
        }
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !io.KeyCtrl && !io.KeyShift) {
            drag_ = {};
            if (under_mouse != nothing) {
                session.focus_request = Panel::controllers;
            } else {
                add_at_ = mouse;
                open_add_menu_ = true;
            }
        }
    }
    const bool pulled = ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left);
    drag_.moved = drag_.moved || pulled;
    if ((pulled && drag_.kind == Kind::view) ||
        (ImGui::IsWindowHovered() && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0F))) {
        center_.x -= io.MouseDelta.x / (zoom_ * unit);
        center_.y -= io.MouseDelta.y / (zoom_ * unit);
    }
    if (pulled && drag_.kind == Kind::objects &&
        session.project().has_module(static_cast<std::int64_t>(drag_.slot))) {
        session.edit(
            "Move the modules",
            [&](core::Project& next) {
                // All keep their distance from the one that is held.
                const auto& module = *next.modules[drag_.slot];
                const auto& look = session.module_look;
                return core::move_modules(
                    next, session.modules().slots(),
                    moved(look.nearest(mouse.x - drag_.start.x) - static_cast<double>(module.x)),
                    moved(look.nearest(mouse.y - drag_.start.y) - static_cast<double>(module.y)));
            },
            "drag-modules");
    }
    if (ImGui::IsItemDeactivated()) {
        session.document().history().end_merge();
        if (link_from_ != nothing && !link_by_keys_) {
            if (under_mouse != nothing) {
                end_link(session, under_mouse);
            }
            link_from_ = nothing;
        } else if (drag_.kind == Kind::objects && !drag_.moved) {
            session.select_module(drag_.slot);
        } else if (drag_.kind == Kind::frame) {
            std::vector<std::size_t> slots;
            const auto& modules = session.project().modules;
            const ImVec2 start{middle.x + (drag_.start.x - center_.x) * zoom_ * unit,
                               middle.y + (drag_.start.y - center_.y) * zoom_ * unit};
            for (std::size_t i = 0; i < modules.size() && drag_.moved; ++i) {
                if (!visible(session, i)) {
                    continue;
                }
                const auto position = position_of(*modules[i]);
                const auto half = half_of(*modules[i]);
                if (position.x + half.x > std::min(start.x, io.MousePos.x) &&
                    position.x - half.x < std::max(start.x, io.MousePos.x) &&
                    position.y + half.y > std::min(start.y, io.MousePos.y) &&
                    position.y - half.y < std::max(start.y, io.MousePos.y)) {
                    slots.push_back(i);
                }
            }
            if (io.KeyCtrl) {
                const auto& before = session.modules().slots();
                slots.insert(slots.end(), before.begin(), before.end());
            }
            // Something always stays selected.
            session.select_modules(slots.empty() ? std::vector{session.module} : slots);
        }
        drag_ = {};
    }
    if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
        link_from_ = nothing;
        if (under_mouse != nothing) {
            choose(under_mouse);
        }
        ImGui::SetWindowFocus();
        session.open_menu_here(Panel::modules);
    }

    const auto& modules = session.project().modules;
    auto& list = *ImGui::GetWindowDrawList();
    const ImVec2 corner{origin.x + area.x, origin.y + area.y};
    list.AddRectFilled(origin, corner, theme.background);
    list.PushClipRect(origin, corner, true);
    draw_grid(session, origin, corner,
              {middle.x - center_.x * zoom_ * unit, middle.y - center_.y * zoom_ * unit},
              zoom_ * unit);
    for (std::size_t to = 0; to < modules.size(); ++to) {
        for (std::size_t n = 0; modules[to] && n < modules[to]->inputs.size(); ++n) {
            const auto from = modules[to]->inputs[n];
            if (!session.project().has_module(from) || !visible(session, to) ||
                !visible(session, static_cast<std::size_t>(from))) {
                continue;
            }
            const auto a = position_of(*modules[static_cast<std::size_t>(from)]);
            const auto b = position_of(*modules[to]);
            const bool bright =
                to == session.module || static_cast<std::size_t>(from) == session.module;
            const auto color = bright ? theme.cursor : theme.link;
            const auto target = core::link_target(*modules[to], n);
            // It is bright at the source, and an arrow in the middle shows the direction too.
            add_fading_line(list, a, b, color, 1.5F * unit);
            const float length = std::hypot(b.x - a.x, b.y - a.y);
            if (length > 1) {
                const ImVec2 along{(b.x - a.x) / length * 6 * unit,
                                   (b.y - a.y) / length * 6 * unit};
                const ImVec2 tip{(a.x + b.x) / 2 + along.x, (a.y + b.y) / 2 + along.y};
                const ImVec2 tail{tip.x - along.x * 2, tip.y - along.y * 2};
                const ImVec2 left{tail.x - along.y, tail.y + along.x};
                const ImVec2 right{tail.x + along.y, tail.y - along.x};
                if (target == 0) {
                    list.AddTriangleFilled(tip, left, right, color);
                    continue;
                }
                // Links to controllers have an empty arrow and a name. Several between the same
                // modules lie on each other, but their names don't.
                list.AddTriangle(tip, left, right, color, 1.5F * unit);
                float line = 0.0F;
                for (std::size_t earlier = 0; earlier < n; ++earlier) {
                    if (modules[to]->inputs[earlier] == from &&
                        core::link_target(*modules[to], earlier) != 0) {
                        line += ImGui::GetTextLineHeight();
                    }
                }
                draw_text(list, {(a.x + b.x) / 2 + 9 * unit, (a.y + b.y) / 2 + line},
                          bright ? theme.text : theme.dim, target_name(*modules[to], target),
                          14 * ImGui::GetFontSize());
            }
        }
    }
    if (link_from_ != nothing &&
        session.project().has_module(static_cast<std::int64_t>(link_from_))) {
        const auto& end = session.selected_module();
        const auto to = link_by_keys_ && end != nullptr ? position_of(*end) : io.MousePos;
        list.AddLine(position_of(*modules[link_from_]), to, theme.playhead_line, 2 * unit);
    } else {
        link_from_ = nothing;
    }
    const auto& load = session.load().modules;
    const bool any_solo = std::ranges::any_of(modules, [](const auto& module) {
        return module && (module->flags & core::Module::flag_solo) != 0;
    });
    const auto& look = session.module_look;
    const auto picture_of = [&look](const core::Module& module) {
        return module.picture.value_or(look.picture);
    };
    session.watch_modules = look.level || std::ranges::any_of(modules, [&](const auto& module) {
                                return module && picture_of(*module) != ModulePicture::none;
                            });
    for (std::size_t i = 0; i < modules.size(); ++i) {
        if (!visible(session, i)) {
            continue;
        }
        const auto& module = *modules[i];
        const auto position = position_of(module);
        const auto half = half_of(module);
        const ImVec2 from{position.x - half.x, position.y - half.y};
        const ImVec2 to{position.x + half.x, position.y + half.y};
        if (to.x < origin.x || from.x > corner.x || to.y < origin.y || from.y > corner.y) {
            continue;
        }
        const bool solo = (module.flags & core::Module::flag_solo) != 0;
        const bool mute = !any_solo && (module.flags & core::Module::flag_mute) != 0;
        const auto fill = mute ? theme.beat : node_color(theme, module);
        const auto ink = mute ? theme.dim : text_on(theme, fill);
        list.AddRectFilled(from, to, fill, 5 * node_scale);
        draw_picture(session, picture_of(module), i, from, to, with_alpha(ink, 0.4F));
        const bool selected = session.modules().contains(i);
        if (selected && session.modules().slots().size() > 1) {
            list.AddRectFilled(from, to, theme.selection, 5 * node_scale);
        }
        list.AddRect(from, to, selected ? theme.cursor : theme.grid, 5 * node_scale,
                     i == session.module && session.focused == Panel::modules ? 2.5F * unit
                                                                              : 1.0F * unit);
        const float inset = 5 * unit;
        const float width = to.x - from.x - 2 * inset;
        const float level = look.level ? meter_length(session.module_level(i)) : 0.0F;
        if (level > 0) {
            const float bottom = to.y - 2 * unit;
            list.AddRectFilled({from.x + inset, bottom - 3 * unit},
                               {from.x + inset + width * level, bottom},
                               session.module_level(i) > 1 ? theme.clipping : theme.level);
        }
        draw_text(list, {from.x + inset, from.y + 2 * unit}, ink,
                  std::format("{:02X} {}", i, module.name), width);
        if (to.y - from.y > ImGui::GetTextLineHeight() * 2) {
            std::string state = solo ? "solo " : (mute ? "mute " : "");
            if (i < load.size() && load[i] >= 0.0005F) {
                state += std::format("{:.1f} %", static_cast<double>(load[i]) * 100.0);
            }
            draw_text(list, {from.x + inset, from.y + 2 * unit + ImGui::GetTextLineHeight()},
                      with_alpha(ink, 0.6F), state, width);
        }
    }
    if (drag_.kind == Kind::frame && drag_.moved) {
        const ImVec2 start{middle.x + (drag_.start.x - center_.x) * zoom_ * unit,
                           middle.y + (drag_.start.y - center_.y) * zoom_ * unit};
        list.AddRectFilled({std::min(start.x, io.MousePos.x), std::min(start.y, io.MousePos.y)},
                           {std::max(start.x, io.MousePos.x), std::max(start.y, io.MousePos.y)},
                           theme.selection);
    }
    list.PopClipRect();
}

void GraphView::draw_picture(Session& session, ModulePicture picture, std::size_t slot, ImVec2 from,
                             ImVec2 to, ImU32 color) {
    switch (picture) {
    case ModulePicture::none:
        break;
    case ModulePicture::oscilloscope:
    case ModulePicture::points:
    case ModulePicture::bars:
    case ModulePicture::mirrored_bars:
        draw_wave(session, picture, slot, from, to, color);
        break;
    case ModulePicture::stereo:
        draw_stereo(session, slot, from, to, color);
        break;
    case ModulePicture::spectrum:
        draw_spectrum(session, slot, from, to, color);
        break;
    }
}

void GraphView::draw_wave(Session& session, ModulePicture picture, std::size_t slot, ImVec2 from,
                          ImVec2 to, ImU32 color) {
    constexpr std::size_t shown = engine::Signals::points / 2;
    engine::Signals::Wave wave{};
    session.player().read_wave(slot, wave);
    if (std::ranges::all_of(wave, [](float point) { return std::fabs(point) < 0.001F; })) {
        return;
    }
    const auto start = editor::wave_start(wave, shown);
    const float middle = (from.y + to.y) / 2;
    std::array<ImVec2, shown> line{};
    for (std::size_t i = 0; i < shown; ++i) {
        const float x = static_cast<float>(i) / static_cast<float>(shown - 1);
        line[i] = {from.x + (to.x - from.x) * x,
                   middle - std::clamp(wave[start + i], -1.0F, 1.0F) * (to.y - from.y) * 0.45F};
    }
    auto& list = *ImGui::GetWindowDrawList();
    const float unit = ImGui::GetFontSize() / 13.0F;
    if (picture == ModulePicture::oscilloscope) {
        list.AddPolyline(line.data(), static_cast<int>(line.size()), color, unit);
        return;
    }
    if (picture == ModulePicture::points) {
        for (std::size_t i = 0; i < shown; i += 2) {
            add_point(list, line[i], unit, color);
        }
        return;
    }
    // Each bar has the point that is farthest from the middle.
    constexpr std::size_t points_per_bar = 4;
    const float width = (to.x - from.x) / static_cast<float>(shown / points_per_bar);
    for (std::size_t i = 0; i < shown; i += points_per_bar) {
        float height = 0.0F;
        for (std::size_t n = i; n < i + points_per_bar; ++n) {
            const float other = line[n].y - middle;
            height = std::fabs(other) > std::fabs(height) ? other : height;
        }
        const float left = from.x + static_cast<float>(i / points_per_bar) * width;
        const float opposite = picture == ModulePicture::mirrored_bars ? -height : 0.0F;
        list.AddRectFilled({left, middle + std::min(height, opposite)},
                           {left + width * 0.75F, middle + std::max(height, opposite)}, color);
    }
}

void GraphView::draw_stereo(Session& session, std::size_t slot, ImVec2 from, ImVec2 to,
                            ImU32 color) {
    engine::Signals::Sound sound{};
    engine::Signals::Sound side{};
    session.player().read_sound(slot, sound);
    session.player().read_side(slot, side);
    const auto silent = [](float value) { return std::fabs(value) < 0.001F; };
    if (std::ranges::all_of(sound, silent) && std::ranges::all_of(side, silent)) {
        return;
    }
    // What both channels share goes up and down, and what differs sideways. Sound of the left
    // channel alone leans to the left.
    constexpr std::size_t step = 8;
    const ImVec2 middle{(from.x + to.x) / 2, (from.y + to.y) / 2};
    const float radius = std::min(to.x - from.x, to.y - from.y) * 0.45F;
    for (std::size_t i = 0; i < sound.size(); i += step) {
        add_point(*ImGui::GetWindowDrawList(),
                  {middle.x + std::clamp(side[i], -1.0F, 1.0F) * radius,
                   middle.y - std::clamp(sound[i], -1.0F, 1.0F) * radius},
                  ImGui::GetFontSize() / 13.0F, color);
    }
}

void GraphView::draw_spectrum(Session& session, std::size_t slot, ImVec2 from, ImVec2 to,
                              ImU32 color) {
    engine::Signals::Sound sound{};
    session.player().read_sound(slot, sound);
    if (std::ranges::all_of(sound, [](float value) { return std::fabs(value) < 0.001F; })) {
        return;
    }
    std::array<float, 48> levels{};
    analyser_.draw(sound, session.sample_rate(), levels);
    auto& list = *ImGui::GetWindowDrawList();
    const float width = (to.x - from.x) / static_cast<float>(levels.size());
    for (std::size_t i = 0; i < levels.size(); ++i) {
        if (levels[i] > 0) {
            const float left = from.x + static_cast<float>(i) * width;
            list.AddRectFilled({left, to.y - (to.y - from.y) * levels[i]},
                               {left + width * 0.75F, to.y}, color);
        }
    }
}

void GraphView::draw_grid(const Session& session, ImVec2 origin, ImVec2 corner, ImVec2 zero,
                          float zoom) {
    const float narrowest = ImGui::GetFontSize();
    float step = static_cast<float>(session.module_look.grid) * zoom;
    if (session.module_look.grid <= 1 || step <= 0) {
        return;
    }
    // Far away, only every second line is drawn, or every fourth.
    while (step < narrowest) {
        step *= 2;
    }
    auto& list = *ImGui::GetWindowDrawList();
    const auto color = with_alpha(session.theme.grid, 0.5F);
    for (float x = zero.x + std::ceil((origin.x - zero.x) / step) * step; x < corner.x; x += step) {
        list.AddLine({x, origin.y}, {x, corner.y}, color);
    }
    for (float y = zero.y + std::ceil((origin.y - zero.y) / step) * step; y < corner.y; y += step) {
        list.AddLine({origin.x, y}, {corner.x, y}, color);
    }
}

bool GraphView::visible(const Session& session, std::size_t slot) const {
    const auto& modules = session.project().modules;
    if (slot >= modules.size() || !modules[slot]) {
        return false;
    }
    const auto layer = modules[slot]->layer;
    const bool hidden = layer >= 0 && layer < core::EditLimits::module_layers &&
                        (hidden_layers_ >> static_cast<unsigned>(layer) & 1U) != 0;
    return !hidden || session.modules().contains(slot);
}

void GraphView::draw_settings(Session& session) {
    auto& look = session.module_look;
    if (ImGui::BeginMenu("Picture of the sound")) {
        for (std::size_t i = 0; i < picture_labels.size(); ++i) {
            const auto picture = static_cast<ModulePicture>(i);
            if (ImGui::MenuItem(picture_labels.at(i), nullptr, look.picture == picture)) {
                look.picture = picture;
            }
        }
        ImGui::EndMenu();
    }
    ImGui::MenuItem("Level meter", nullptr, &look.level);
    if (ImGui::BeginMenu("Grid")) {
        if (ImGui::MenuItem("None", nullptr, look.grid == 0)) {
            look.grid = 0;
        }
        for (const std::int32_t grid : {8, 16, 32, 64, 128}) {
            if (ImGui::MenuItem(std::to_string(grid).c_str(), nullptr, look.grid == grid)) {
                look.grid = grid;
            }
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Layers")) {
        for (std::int32_t layer = 0; layer < core::EditLimits::module_layers; ++layer) {
            const auto count = std::ranges::count_if(
                session.project().modules, [&](const auto& m) { return m && m->layer == layer; });
            const auto bit = 1U << static_cast<unsigned>(layer);
            if (ImGui::MenuItem(std::format("Layer {} ({})", layer + 1, count).c_str(), nullptr,
                                (hidden_layers_ & bit) == 0)) {
                hidden_layers_ ^= bit;
            }
        }
        ImGui::EndMenu();
    }
}

void GraphView::draw_properties(Session& session) {
    const auto* const module = session.selected_module();
    if (module == nullptr) {
        ImGui::TextUnformatted("No module is selected.");
        return;
    }
    // References stay valid until the next frame, but show the old state.
    const auto& slots = session.modules().slots();
    if (slots.size() > 1) {
        text(std::format("All but the name changes for {} modules.", slots.size()));
    }
    if (std::string name = module->name; edit_text("Name", name, ImGui::GetFontSize() * 14)) {
        session.edit(
            "Rename the module",
            [&](core::Project& next) { next.modules[session.module]->name = name; },
            std::format("module-name:{}", session.module));
    }
    const auto shown =
        ImGui::ColorConvertU32ToFloat4(node_color(session.theme, *session.selected_module()));
    const auto byte = [](float part) {
        return static_cast<std::uint8_t>(std::lround(part * 255.0F));
    };
    core::Color color{byte(shown.x), byte(shown.y), byte(shown.z)};
    if (edit_color("Colour", color)) {
        session.edit(
            "Change the colour of modules",
            [&](core::Project& next) { return core::set_module_color(next, slots, color); },
            "module-color");
    }
    ImGui::BeginDisabled(!session.selected_module()->color);
    if (ImGui::Button("Colour of its kind")) {
        session.edit("Remove the colour of modules", [&](core::Project& next) {
            return core::set_module_color(next, slots, std::nullopt);
        });
    }
    ImGui::EndDisabled();
    const auto size = static_cast<std::int32_t>(std::clamp(session.selected_module()->scale,
                                                           core::EditLimits::smallest_module,
                                                           core::EditLimits::largest_module));
    const auto percent = [](std::int32_t value) { return (value * 100 + 128) / 256; };
    if (auto wanted = percent(size);
        edit_number("Size in percent", wanted, percent(core::EditLimits::smallest_module),
                    percent(core::EditLimits::largest_module), ImGui::GetFontSize() * 7)) {
        session.edit("Change the size of modules", [&](core::Project& next) {
            for (const auto slot : slots) {
                next.modules[slot]->scale = static_cast<std::uint32_t>((wanted * 256 + 50) / 100);
            }
        });
    }
    // A file can contain any layer.
    if (auto layer =
            std::clamp(session.selected_module()->layer, -1, core::EditLimits::module_layers) + 1;
        edit_number("Layer", layer, 1, core::EditLimits::module_layers, ImGui::GetFontSize() * 7)) {
        session.edit("Change the layer of modules", [&](core::Project& next) {
            return core::set_module_layer(next, slots, layer - 1);
        });
    }
    const auto own = session.selected_module()->picture;
    const auto choose = [&](std::optional<ModulePicture> picture) {
        session.edit("Change the picture of modules", [&](core::Project& next) {
            return core::set_module_picture(next, slots, picture);
        });
    };
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
    if (ImGui::BeginCombo("Picture of the sound",
                          own ? picture_labels.at(static_cast<std::size_t>(*own))
                              : "As in the menu of the modules")) {
        if (ImGui::Selectable("As in the menu of the modules", !own)) {
            choose(std::nullopt);
        }
        for (std::size_t i = 0; i < picture_labels.size(); ++i) {
            const auto picture = static_cast<ModulePicture>(i);
            if (ImGui::Selectable(picture_labels.at(i), own == picture)) {
                choose(picture);
            }
        }
        ImGui::EndCombo();
    }
    draw_midi_notes(session);
    draw_midi_output(session);
}

void GraphView::draw_midi_notes(Session& session) {
    using When = core::MidiNotes::When;
    constexpr std::array names{"While it is selected", "Always", "Never"};
    const auto change = [&](auto set) {
        session.edit("Change who plays MIDI notes", [&](core::Project& next) {
            for (const auto slot : session.modules().slots()) {
                set(next.modules[slot]->midi_notes);
            }
        });
    };
    auto notes = session.selected_module()->midi_notes;
    ImGui::BeginDisabled(session.module == 0); // The output plays nothing.
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
    if (ImGui::BeginCombo("Plays notes from MIDI",
                          names.at(static_cast<std::size_t>(notes.when)))) {
        for (std::size_t i = 0; i < names.size(); ++i) {
            const auto when = static_cast<When>(i);
            if (ImGui::Selectable(names.at(i), when == notes.when) && when != notes.when) {
                change([&](core::MidiNotes& other) { other.when = when; });
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Several modules can play at once, each on a channel of its own");
    ImGui::BeginDisabled(notes.when == When::never);
    if (edit_channel("MIDI channel", notes.channel)) {
        change([&](core::MidiNotes& other) { other.channel = notes.channel; });
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
}

void GraphView::draw_midi_output(Session& session) {
    using core::MidiOutput;
    const auto change = [&](auto set) {
        session.edit("Change the MIDI output", [&](core::Project& next) {
            for (const auto slot : session.modules().slots()) {
                set(next.modules[slot]->midi_output);
            }
        });
    };
    const auto output = session.selected_module()->midi_output;
    const float unit = ImGui::GetFontSize();
    ImGui::BeginDisabled(session.module == 0);
    ImGui::SetNextItemWidth(unit * 14);
    const auto shown = output.port.empty() ? std::string("No device") : output.port;
    if (ImGui::BeginCombo("Plays a MIDI device", shown.c_str())) {
        const auto choice = [&](int id, const std::string& port, const std::string& label) {
            ImGui::PushID(id);
            const auto place = ImGui::GetCursorPos();
            if (ImGui::Selectable("##port", port == output.port) && port != output.port) {
                change([&](MidiOutput& other) { other.port = port; });
            }
            ImGui::SetCursorPos(place);
            text(label);
            ImGui::PopID();
        };
        choice(0, {}, "No device");
        const auto& ports = session.midi_outputs;
        for (std::size_t i = 0; i < ports.size(); ++i) {
            choice(static_cast<int>(i) + 1, ports[i], ports[i]);
        }
        if (!output.port.empty() && std::ranges::find(ports, output.port) == ports.end()) {
            choice(-1, output.port, output.port + " (not connected)");
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("The device plays the notes that this module gets, and controllers 80 to "
                          "FF in patterns");
    ImGui::BeginDisabled(output.port.empty());
    // Counted from 1, as most devices show them, so that 0 is free.
    if (std::int32_t channel = output.channel;
        edit_number("Channel of the device", channel, 1, MidiOutput::channels, unit * 7)) {
        change([&](MidiOutput& other) { other.channel = static_cast<std::uint8_t>(channel); });
    }
    if (auto program = output.program + 1; edit_number("Program (0: as it is)", program, 0,
                                                       MidiOutput::highest_program + 1, unit * 7)) {
        change([&](MidiOutput& other) { other.program = static_cast<std::int16_t>(program - 1); });
    }
    if (auto bank = output.bank + 1;
        edit_number("Bank (0: as it is)", bank, 0, MidiOutput::highest_bank + 1, unit * 7)) {
        change([&](MidiOutput& other) { other.bank = static_cast<std::int16_t>(bank - 1); });
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
}

void GraphView::paste(Session& session) {
    const auto& copied = session.module_clipboard.modules;
    if (copied.empty()) {
        return;
    }
    // Where they came from, or beside it if something is there.
    std::int32_t shift = 0;
    const auto taken = [&](const core::Module& module) {
        return std::ranges::any_of(session.project().modules, [&](const auto& other) {
            return other && other->x == std::int64_t{module.x} + shift &&
                   other->y == std::int64_t{module.y} + shift;
        });
    };
    while (shift < copy_step * 64 && std::ranges::any_of(copied, taken)) {
        shift += copy_step;
    }
    std::vector<std::size_t> added;
    session.edit("Paste modules", [&](core::Project& next) {
        added = core::paste_modules(next, session.module_clipboard, shift, shift);
        return !added.empty();
    });
    if (!added.empty()) {
        session.select_modules(std::move(added));
    }
}

void GraphView::write_controllers(Session& session) {
    const auto* const module = session.selected_module();
    const auto type = module != nullptr ? editor::module_type_of(*module) : std::nullopt;
    const auto controls = type ? editor::controls_of(*module, *type) : std::vector<core::Control>();
    if (controls.empty()) {
        session.message = "This module has no controllers that patterns can change";
    } else if (session.pattern() == nullptr) {
        session.message = "There is no pattern to write to";
    } else if (!session.edit("Write the controllers", [&](core::Project& next) {
                   return core::write_controls(*core::pattern_for_slot(next, session.pattern_slot),
                                               session.cursor.track, session.write_line(),
                                               session.module, controls);
               })) {
        session.message =
            std::format("{} empty cells are needed from the cursor on, one for each controller",
                        controls.size());
    }
}

void GraphView::perform(Session& session, Action action) {
    switch (action) {
    case Action::add_module:
        add_at_.reset();
        open_add_menu_ = true;
        break;
    case Action::cut:
    case Action::copy:
        // The output stays where it is.
        if (auto clip = core::copy_modules(session.project(), session.modules().slots());
            !clip.modules.empty()) {
            session.module_clipboard = std::move(clip);
        }
        if (action == Action::copy) {
            break;
        }
        [[fallthrough]];
    case Action::delete_module:
        if (!session.edit(action == Action::cut ? "Cut modules" : "Delete modules",
                          [&](core::Project& next) {
                              return core::remove_modules(next, session.modules().slots());
                          })) {
            session.message = "The output can't be deleted";
        }
        break;
    case Action::paste:
        paste(session);
        break;
    case Action::select_all: {
        std::vector<std::size_t> all;
        for (std::size_t i = 0; i < session.project().modules.size(); ++i) {
            if (visible(session, i)) {
                all.push_back(i);
            }
        }
        if (!all.empty()) {
            session.select_modules(std::move(all));
        }
        break;
    }
    case Action::duplicate_module: {
        std::vector<std::size_t> added;
        session.edit("Duplicate modules", [&](core::Project& next) {
            added = core::duplicate_modules(next, session.modules().slots(), copy_step, copy_step);
            return !added.empty();
        });
        if (!added.empty()) {
            session.select_modules(std::move(added));
        }
        break;
    }
    case Action::detach_module:
        session.edit("Remove links", [&](core::Project& next) {
            return core::detach_modules(next, session.modules().slots());
        });
        break;
    case Action::module_left:
        go(session, -1, 0, false);
        break;
    case Action::module_right:
        go(session, 1, 0, false);
        break;
    case Action::module_up:
        go(session, 0, -1, false);
        break;
    case Action::module_down:
        go(session, 0, 1, false);
        break;
    case Action::next_module:
    case Action::previous_module:
    case Action::next_synth:
    case Action::previous_synth:
        session.select_module(editor::neighbour_module(
            session.project(), session.module,
            action == Action::next_module || action == Action::next_synth,
            action == Action::next_synth || action == Action::previous_synth));
        break;
    case Action::find_module:
        open_find_menu_ = true;
        break;
    case Action::connect_controller:
        if (const auto* const module = session.selected_module();
            module == nullptr || !editor::sends_values(*module)) {
            session.message = "Only modules that send values, such as MultiCtl or Sound2Ctl, can "
                              "move a controller of another";
            break;
        }
        [[fallthrough]];
    case Action::connect_module:
        if (session.module != 0) {
            link_to_controller_ = action == Action::connect_controller;
            link_from_ = session.module;
            link_by_keys_ = true;
            session.focus_request = Panel::modules;
        }
        break;
    case Action::mute_module:
        toggle_flag(session, core::Module::flag_mute, "Mute");
        break;
    case Action::solo_module:
        toggle_flag(session, core::Module::flag_solo, "Solo");
        break;
    case Action::bypass_module:
        toggle_flag(session, core::Module::flag_bypass, "Bypass");
        break;
    case Action::unmute_modules:
        session.edit("Turn off mute and solo", editor::unmute_all);
        break;
    case Action::randomize_module: {
        const auto seed = session.random_seed++;
        if (!session.edit("Randomize the controllers", [&](core::Project& next) {
                bool any = false;
                for (const auto slot : session.modules().slots()) {
                    auto& module = *next.modules[slot];
                    if (const auto type = editor::module_type_of(module)) {
                        any |= editor::randomize(module, *type,
                                                 seed + static_cast<std::uint32_t>(slot) * 65537U);
                    }
                }
                return any;
            })) {
            session.message = "There are no controllers to change";
        }
        break;
    }
    case Action::make_metamodule: {
        editor::MadeMetaModule made;
        session.edit("Make a MetaModule", [&](core::Project& next) {
            made = editor::make_metamodule(next, session.modules().slots(), session.depth());
            return made.slot.has_value();
        });
        if (made.slot) {
            session.select_module(*made.slot);
        }
        session.message = std::move(made.message);
        break;
    }
    case Action::open_song_inside:
        session.open_inside(session.module);
        break;
    case Action::toggle_linking:
        session.linking = !session.linking;
        break;
    case Action::larger_module:
    case Action::smaller_module:
        resize(session, session.modules().slots(), action == Action::larger_module);
        break;
    case Action::module_properties:
        session.show_module_properties = true;
        break;
    case Action::write_controllers:
        write_controllers(session);
        break;
    default:
        break;
    }
}

} // namespace tracker::app
