#include "app/views.h"
#include "app/widgets.h"
#include "formats/file_io.h"
#include "formats/project_file.h"

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace tracker::app {

namespace {

const modules::ControllerInfo* find_controller(const std::optional<editor::ModuleType>& type,
                                               std::uint32_t number) {
    if (!type || number == editor::Envelope::no_controller) {
        return nullptr;
    }
    const auto found =
        std::ranges::find_if(type->controllers, [&](const modules::ControllerInfo& info) {
            return info.sunvox_number == number;
        });
    return found == type->controllers.end() ? nullptr : &*found;
}

} // namespace

void ModuleView::read_effect(Session& session, const core::Module& module) {
    const auto file = editor::effect_file(module);
    if (effect_ && effect_->song == session.songs && effect_->module == session.module &&
        std::ranges::equal(effect_->file, file)) {
        return;
    }
    effect_ = EffectInside{
        session.songs, session.module, {file.begin(), file.end()}, editor::read_effect(module), {}};
    if (effect_->effect) {
        effect_->type = editor::module_type_of(*effect_->effect);
    }
}

void ModuleView::load_effect(Session& session, std::size_t slot, const ChosenFile& chosen) {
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
    const auto read = formats::read_module(file.bytes);
    if (!read.value) {
        session.message = read.error;
        return;
    }
    const auto* const type = editor::find_module_type(read.value->type);
    if (type == nullptr || !editor::can_be_effect(*type->descriptor)) {
        session.message = "Only a module that changes sound can be the effect";
        return;
    }
    std::string error;
    session.edit("Load an effect", [&](core::Project& next) {
        error = editor::write_effect(*next.modules[slot], *read.value);
        return error.empty();
    });
    if (!error.empty()) {
        session.message = error;
    } else if (!read.issues.empty()) {
        session.message = "Not everything in the module is supported";
    }
}

void ModuleView::draw_effect(Session& session, Platform& platform, const core::Module& module) {
    ImGui::SeparatorText("Effect inside");
    ImGui::PushID("effect");
    const auto slot = session.module;
    read_effect(session, module);

    // Others that change sound can be loaded, but some of them are silent without notes.
    static const auto types = [] {
        std::vector<const editor::ModuleType*> result{nullptr};
        for (const auto& type : editor::module_types()) {
            if (type.descriptor->category == modules::Category::effect &&
                editor::can_be_effect(*type.descriptor)) {
                result.push_back(&type);
            }
        }
        return result;
    }();
    std::vector<std::string> names;
    for (const auto* const type : types) {
        names.emplace_back(type == nullptr ? "none" : type->descriptor->name);
    }
    const auto current = std::ranges::find_if(types, [&](const editor::ModuleType* type) {
        return type == nullptr
                   ? effect_->file.empty()
                   : effect_->effect && type->descriptor->sunvox_type == effect_->effect->type;
    });
    if (current == types.end()) {
        names.emplace_back(effect_->type ? effect_->type->descriptor->name : "unknown");
    }
    auto chosen = static_cast<std::int32_t>(current - types.begin());
    ImGui::SetNextItemWidth(-1);
    if (choose("##type", chosen, names)) {
        const auto* const type = types[static_cast<std::size_t>(chosen)];
        std::string error;
        session.edit(type == nullptr ? "Remove the effect" : "Choose an effect",
                     [&](core::Project& next) {
                         auto& sampler = *next.modules[slot];
                         if (type == nullptr) {
                             return editor::remove_effect(sampler);
                         }
                         error = editor::write_effect(sampler, editor::make_module(*type));
                         return error.empty();
                     });
        if (!error.empty()) {
            session.message = error;
        }
        read_effect(session, *session.selected_module());
    }
    ImGui::SetItemTooltip("Every note goes through a module of its own, before the envelopes for "
                          "volume and panning");
    if (ImGui::Button("Load a module...")) {
        platform.choose_file(FileKind::open_module, {},
                             [this, &session, slot, song = session.songs](const ChosenFile& file) {
                                 if (song == session.songs) { // Slots mean others by now.
                                     load_effect(session, slot, file);
                                 }
                             });
        read_effect(session, *session.selected_module());
    }
    ImGui::SetItemTooltip("Such as one that was set up in the song and then saved");
    if (!effect_->effect) {
        if (!effect_->file.empty()) {
            ImGui::TextUnformatted("The effect can't be read.");
        }
        ImGui::PopID();
        return;
    }
    const auto& effect = *effect_->effect;
    same_line_if(text_button_width("Save it as..."));
    if (ImGui::Button("Save it as...")) {
        platform.choose_file(FileKind::save_module, {}, [&session, effect](const ChosenFile& file) {
            if (!file.error.empty() || file.path.empty()) {
                session.message = file.error;
                return;
            }
            auto path = file.path;
            if (path.extension().empty()) {
                path += ".trackermodule";
            }
            const auto written = formats::write_module(effect);
            session.message =
                written.error.empty() ? formats::replace_file(path, written.bytes) : written.error;
        });
    }
    const auto& sampler = *session.selected_module();
    if (!effect_->type) {
        ImGui::TextWrapped("This type of module can't be played yet. The notes sound without it.");
    } else if (effect_->type->descriptor->category == modules::Category::synth) {
        ImGui::TextWrapped("An instrument can't be the effect: the Sampler is silent.");
    } else if (!editor::uses_effect(sampler)) {
        ImGui::TextWrapped("The effect is off, because none of its envelopes is on.");
    }
    if (!effect_->type) {
        ImGui::PopID();
        return;
    }

    // An envelope that is on decides about its controller.
    std::array<std::uint32_t, modules::Sampler::effect_envelopes> moved{};
    for (std::size_t i = 0; i < moved.size(); ++i) {
        const auto envelope = editor::read_envelope(
            sampler, static_cast<editor::EnvelopeKind>(
                         static_cast<std::size_t>(editor::EnvelopeKind::effect_1) + i));
        moved[i] = envelope.on ? envelope.controller : editor::Envelope::no_controller;
    }
    const auto type = *effect_->type;
    const auto groups = editor::controller_groups(type.controllers);
    const auto& colors = session.theme.controller_groups;
    for (std::size_t i = 0; i < type.controllers.size(); ++i) {
        const auto& info = type.controllers[i];
        if (!editor::is_listed(info)) {
            continue;
        }
        ImGui::PushID(static_cast<int>(i));
        const auto value = editor::controller_value(effect, info);
        const auto value_choices = value_names(info);
        auto bar = controller_bar(info, value, value_choices, colors[groups[i] % colors.size()]);
        if (info.sunvox_number != 0) {
            bar.number = std::format("{:02X}", info.sunvox_number);
        }
        for (std::size_t k = 0; k < moved.size(); ++k) {
            if (info.sunvox_number != 0 && moved[k] == info.sunvox_number) {
                bar.name += std::format(" (envelope {})", k + 1);
            }
        }
        auto shown = value - info.zero;
        const bool changed = draw_bar(session, bar, shown).changed;
        ImGui::PopID();
        if (changed) {
            auto next_effect = effect;
            editor::set_controller(next_effect, type, info, shown + info.zero);
            std::string error;
            session.edit(
                "Change the effect",
                [&](core::Project& next) {
                    error = editor::write_effect(*next.modules[slot], next_effect);
                    return error.empty();
                },
                std::format("effect:{}:{}", slot, i));
            if (!error.empty()) {
                session.message = error;
            }
        }
    }
    ImGui::PopID();
}

bool ModuleView::choose_effect_controller(editor::Envelope& envelope) const {
    const auto* const current = find_controller(effect_->type, envelope.controller);
    // Names can come from a file, so they are drawn over items without a label.
    const auto name_of = [](std::uint32_t number, const modules::ControllerInfo* info) {
        return number == editor::Envelope::no_controller
                   ? std::string("moves nothing")
                   : std::format("{:02X} {}", number, info == nullptr ? "unknown" : info->name);
    };
    bool changed = false;
    const auto choice = [&](std::uint32_t number, const modules::ControllerInfo* info) {
        const bool selected = number == envelope.controller;
        ImGui::PushID(static_cast<int>(number));
        if (ImGui::Selectable("##choice", selected) && !selected) {
            envelope.controller = number;
            changed = true;
        }
        if (selected) {
            ImGui::SetItemDefaultFocus();
        }
        ImGui::SameLine(0.0F, 0.0F);
        text(name_of(number, info));
        ImGui::PopID();
    };
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##moves", name_of(envelope.controller, current).c_str())) {
        choice(editor::Envelope::no_controller, nullptr);
        if (effect_->type) {
            for (const auto& info : effect_->type->controllers) {
                // The engine can't move the others while a note sounds.
                if (info.sunvox_number != 0 && info.option.count == 0 && !info.needs_prepare) {
                    choice(info.sunvox_number, &info);
                }
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("The controller of the effect that this envelope moves");
    return changed;
}

std::string ModuleView::effect_level(const editor::Envelope& envelope, std::int32_t level) const {
    const auto* const info = find_controller(effect_->type, envelope.controller);
    if (info == nullptr) {
        return std::format("{}", level);
    }
    // As the Sampler does: a share of the whole range, also for switches and lists.
    const auto value = info->min + static_cast<std::int32_t>((std::int64_t{info->max} - info->min) *
                                                             level / envelope.top);
    return controller_bar(*info, value, value_names(*info), 0).value;
}

} // namespace tracker::app
