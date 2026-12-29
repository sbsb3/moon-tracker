#include "editor/metamodule.h"

#include "editor/module_types.h"
#include "formats/project_file.h"
#include "modules/basic_module.h"

#include <algorithm>
#include <map>
#include <utility>

namespace tracker::editor {

namespace {

namespace meta = core::metamodule;

std::span<const std::byte> find(const core::Module& module, std::uint32_t index) {
    const auto data = std::find_if(module.data.rbegin(), module.data.rend(),
                                   [&](const auto& block) { return block.index == index; });
    return data == module.data.rend() ? std::span<const std::byte>() : data->bytes;
}

/// The block with this number, which is added if there is none.
std::vector<std::byte>& open(core::Module& module, std::uint32_t index) {
    const auto data = std::find_if(module.data.rbegin(), module.data.rend(),
                                   [&](const auto& block) { return block.index == index; });
    if (data != module.data.rend()) {
        return data->bytes;
    }
    module.data_slots = std::max(module.data_slots, index + 1);
    // In order, as SunVox writes them.
    const auto place =
        std::ranges::find_if(module.data, [&](const auto& block) { return block.index > index; });
    return module.data.insert(place, {index, {}, std::nullopt, std::nullopt})->bytes;
}

/// Sets controllers that users define to what the song has, except those that `keep` returns.
template <typename Keep> void set_user_values(core::Module& module, Keep keep) {
    const auto type = module_type_of(module);
    if (!type) {
        return;
    }
    const auto count = read_user_controllers(module).size();
    module.controllers.resize(std::min(module.controllers.size(), meta::fixed_controllers + count));
    for (std::size_t i = 0; i < count; ++i) {
        const auto& info = type->controllers[meta::fixed_controllers + i];
        const std::optional<std::int32_t> kept = keep(i);
        set_controller(module, *type, info, kept.value_or(info.initial));
    }
}

/// Replaces the song. The module's controllers get what the new one has.
void put_song(core::Module& module, std::vector<std::byte> file, const core::Project& project) {
    open(module, meta::song_block) = std::move(file);
    if (const auto type = module_type_of(module)) {
        // Volume, BPM and ticks per line.
        set_controller(module, *type, type->controllers[0],
                       static_cast<std::int32_t>(std::min(project.global_volume, 1024U)));
        set_controller(module, *type, type->controllers[3], project.bpm);
        set_controller(module, *type, type->controllers[4], project.ticks_per_line);
    }
    set_user_values(module, [](std::size_t) { return std::nullopt; });
}

} // namespace

std::optional<core::Project> read_song_inside(const core::Module& module) {
    const auto* data = meta::find_song(module);
    return data == nullptr ? std::nullopt : formats::read_song(data->bytes, 0).value;
}

std::string write_song_inside(core::Module& module, std::vector<std::byte> file) {
    const auto song = formats::read_song(file, 0);
    if (!song.value) {
        return song.error;
    }
    put_song(module, std::move(file), *song.value);
    return {};
}

std::optional<core::Project> open_song_inside(const core::Module& module) {
    auto song = meta::find_song(module) != nullptr ? read_song_inside(module) : make_project();
    const auto type = module_type_of(module);
    if (!song || !type) {
        return std::nullopt;
    }
    require_output(*song);
    const auto& infos = type->controllers;
    song->global_volume = static_cast<std::uint32_t>(controller_value(module, infos[0]));
    song->bpm = controller_value(module, infos[3]);
    song->ticks_per_line = controller_value(module, infos[4]);
    const auto users = read_user_controllers(module);
    std::map<std::uint32_t, std::optional<ModuleType>> types; // Finding one can take long.
    for (std::size_t i = 0; i < users.size(); ++i) {
        const auto& user = users[i];
        if (user.module == 0 || !song->has_module(user.module)) {
            continue;
        }
        auto& target = *song->modules[user.module];
        const auto [known, added] = types.try_emplace(user.module);
        if (added) {
            known->second = module_type_of(target);
        }
        if (!known->second) {
            continue;
        }
        for (const auto& info : known->second->controllers) {
            if (info.sunvox_number == user.controller && info.option.count == 0) {
                set_controller(target, *known->second, info,
                               controller_value(module, infos[meta::fixed_controllers + i]));
                break;
            }
        }
    }
    return song;
}

std::string store_song_inside(core::Module& module, const core::Project& song) {
    auto written = formats::write_project(song);
    if (written.error.empty()) {
        put_song(module, std::move(written.bytes), song);
    }
    return written.error;
}

std::vector<UserController> read_user_controllers(const core::Module& module) {
    const auto count =
        std::min(static_cast<std::size_t>(modules::read_u8(find(module, meta::options_block), 0)),
                 meta::max_user_controllers);
    const auto mapping = find(module, meta::mapping_block);
    std::vector<UserController> controllers(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto place = i * meta::mapping_size;
        controllers[i].module = static_cast<std::uint32_t>(modules::read_u16(mapping, place));
        controllers[i].controller =
            static_cast<std::uint32_t>(modules::read_u16(mapping, place + 2)) + 1;
        for (const auto byte :
             find(module, meta::first_name_block + static_cast<std::uint32_t>(i))) {
            if (byte == std::byte{0}) {
                break;
            }
            controllers[i].name.push_back(static_cast<char>(byte));
        }
    }
    return controllers;
}

bool write_user_controllers(core::Module& module, std::span<const UserController> controllers) {
    if (controllers.size() > meta::max_user_controllers) {
        return false;
    }
    const auto before = read_user_controllers(module);
    const auto values = module.controllers;

    auto& options = open(module, meta::options_block);
    options.resize(std::max<std::size_t>(options.size(), 8));
    options[0] = static_cast<std::byte>(controllers.size());
    auto& mapping = open(module, meta::mapping_block);
    mapping.assign(meta::max_user_controllers * meta::mapping_size, std::byte{0});
    for (std::size_t i = 0; i < controllers.size(); ++i) {
        const auto& controller = controllers[i];
        const auto place = i * meta::mapping_size;
        const auto number = std::max(controller.controller, 1U) - 1;
        mapping[place] = static_cast<std::byte>(controller.module & 0xFFU);
        mapping[place + 1] = static_cast<std::byte>(controller.module >> 8U & 0xFFU);
        mapping[place + 2] = static_cast<std::byte>(number & 0xFFU);
        mapping[place + 3] = static_cast<std::byte>(number >> 8U & 0xFFU);
    }
    std::erase_if(module.data, [](const core::ModuleData& block) {
        return block.index >= meta::first_name_block &&
               block.index < meta::first_name_block + meta::max_user_controllers;
    });
    for (std::size_t i = 0; i < controllers.size(); ++i) {
        if (!controllers[i].name.empty()) {
            auto& name = open(module, meta::first_name_block + static_cast<std::uint32_t>(i));
            for (const char c : controllers[i].name) {
                name.push_back(static_cast<std::byte>(c));
            }
            name.push_back(std::byte{0});
        }
    }
    set_user_values(module, [&](std::size_t i) -> std::optional<std::int32_t> {
        for (std::size_t old = 0; old < before.size(); ++old) {
            const auto place = meta::fixed_controllers + old;
            if (before[old].module == controllers[i].module &&
                before[old].controller == controllers[i].controller && place < values.size()) {
                return values[place];
            }
        }
        return std::nullopt;
    });
    return true;
}

} // namespace tracker::editor
