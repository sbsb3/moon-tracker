#include "editor/module_types.h"

#include "core/edit.h"
#include "editor/instrument.h"
#include "editor/metamodule.h"
#include "engine/module_factory.h"
#include "formats/project_file.h"

#include <algorithm>
#include <memory>
#include <vector>

namespace tracker::editor {

namespace {

/// Bits of core::Module::flags in SunVox files.
constexpr std::uint32_t common_flags = 0x41;
constexpr std::uint32_t synth_flag = 0x08;
constexpr std::uint32_t effect_flag = 0x10;

struct Catalogue {
    Catalogue() {
        for (const auto type : engine::module_types()) {
            const auto& module = instances.emplace_back(engine::create_module(type));
            types.push_back({&module->descriptor(), module->controllers(), nullptr});
        }
        std::ranges::sort(types, {}, [](const auto& type) { return type.descriptor->name; });
    }

    std::vector<std::unique_ptr<modules::Module>> instances; ///< Own the controller lists.
    std::vector<ModuleType> types;
};

/// The last block with a number counts.
const core::ModuleData* find_data(const core::Module& module, std::uint32_t index) {
    const auto data = std::find_if(module.data.rbegin(), module.data.rend(),
                                   [&](const auto& block) { return block.index == index; });
    return data == module.data.rend() ? nullptr : &*data;
}

void set_option(core::Module& module, const ModuleType& type, const modules::ControllerInfo& info,
                std::int32_t value) {
    // A longer block gives the options in it a value, so they have to be written with it.
    struct Setting {
        modules::OptionBits bits;
        std::int32_t value = 0;
    };
    std::vector<Setting> settings;
    std::size_t size = 0;
    for (const auto& other : type.controllers) {
        if (other.option.count != 0 && other.option.block == info.option.block) {
            settings.push_back(
                {other.option, other.id == info.id ? value : controller_value(module, other)});
            size = std::max(size, std::size_t{other.option.byte} +
                                      (other.option.bit + other.option.count - 1U) / 8U + 1U);
        }
    }
    const auto* found = find_data(module, info.option.block);
    if (found == nullptr) {
        module.data.push_back({info.option.block, {}, std::nullopt, std::nullopt});
        module.data_slots = std::max(module.data_slots, info.option.block + 1U);
        found = &module.data.back();
    }
    auto& bytes = module.data[static_cast<std::size_t>(found - module.data.data())].bytes;
    bytes.resize(std::max(bytes.size(), size));
    for (const auto& [bits, setting] : settings) {
        for (unsigned i = 0; i < bits.count; ++i) {
            const unsigned position = bits.bit + i;
            auto& byte = bytes[bits.byte + position / 8U];
            const auto mask = std::byte{1} << position % 8U;
            byte = (static_cast<unsigned>(setting) >> i & 1U) != 0 ? byte | mask : byte & ~mask;
        }
    }
}

} // namespace

std::span<const ModuleType> module_types() {
    static const Catalogue catalogue; // Never changes.
    return catalogue.types;
}

const ModuleType* find_module_type(std::string_view sunvox_type) {
    for (const auto& type : module_types()) {
        if (type.descriptor->sunvox_type == sunvox_type) {
            return &type;
        }
    }
    return nullptr;
}

bool depends_on_controllers(const ModuleType& type) {
    return std::ranges::any_of(type.controllers,
                               [](const auto& info) { return !info.unit_maxima.empty(); });
}

std::optional<ModuleType> module_type_of(const core::Module& module) {
    const auto* type = find_module_type(module.type);
    if (type == nullptr) {
        return std::nullopt;
    }
    if (depends_on_controllers(*type)) {
        auto list = std::make_shared<modules::ControllerList>();
        for (const auto& info : type->controllers) {
            list->infos.push_back(info.in_unit([&](std::size_t index) {
                return controller_value(module, type->controllers[index]);
            }));
        }
        return ModuleType{type->descriptor, list->infos, std::move(list)};
    }
    if (!type->descriptor->controllers_from_data) {
        return *type;
    }
    const auto instance = engine::create_module(module.type);
    std::vector<modules::DataBlock> blocks;
    for (const auto& data : module.data) {
        blocks.push_back({data.index, data.bytes});
    }
    std::vector<std::string> issues; // The engine reports them.
    instance->load_data(blocks, issues);
    auto list = instance->shared_controllers();
    return ModuleType{type->descriptor, list->infos, std::move(list)};
}

core::Module make_module(const ModuleType& type) {
    core::Module module;
    module.name = type.descriptor->name;
    module.type = type.descriptor->sunvox_type;
    // Some effects take notes too, but only to time themselves.
    const auto category = type.descriptor->category;
    const bool synth = category == modules::Category::synth ||
                       (type.descriptor->accepts_notes && category != modules::Category::effect);
    module.flags = common_flags | (synth ? synth_flag : effect_flag);
    for (const auto& info : type.controllers) {
        if (info.sunvox_number != 0 && info.option.count == 0) {
            set_controller(module, type, info, info.initial);
        }
    }
    if (module.type == sampler_type) {
        make_instrument(module);
    }
    if (module.type == core::metamodule::type) {
        // Something to play, so that it can be heard at once.
        auto song = make_project();
        song.global_volume = 256;
        static_cast<void>(write_song_inside(module, formats::write_project(song).bytes));
    }
    return module;
}

std::int32_t controller_value(const core::Module& module, const modules::ControllerInfo& info) {
    if (info.option.count != 0) {
        const auto* data = find_data(module, info.option.block);
        const auto value =
            data != nullptr ? modules::read_option(data->bytes, info.option) : std::nullopt;
        return value && info.contains(*value) ? *value : info.initial;
    }
    if (info.sunvox_number == 0 || info.sunvox_number > module.controllers.size()) {
        return info.initial;
    }
    const auto value = module.controllers[info.sunvox_number - 1U];
    return info.contains(value) ? value : info.initial;
}

void set_controller(core::Module& module, const ModuleType& type,
                    const modules::ControllerInfo& info, std::int32_t value) {
    if (info.option.count != 0) {
        set_option(module, type, info, std::clamp(value, info.min, info.max));
        return;
    }
    if (info.sunvox_number == 0) {
        return;
    }
    // Controllers that the project leaves out have to keep their defaults.
    while (module.controllers.size() < info.sunvox_number) {
        const auto number = module.controllers.size() + 1;
        const auto other =
            std::ranges::find(type.controllers, number, &modules::ControllerInfo::sunvox_number);
        module.controllers.push_back(other == type.controllers.end() ? 0 : other->initial);
    }
    module.controllers[info.sunvox_number - 1U] = std::clamp(value, info.min, info.limit());
}

void require_output(core::Project& project) {
    if (project.has_module(0)) {
        return;
    }
    core::Module output;
    output.name = "Output";
    output.flags = common_flags | core::Module::flag_output;
    output.x = 512;
    output.y = 512;
    if (project.modules.empty()) {
        project.modules.emplace_back();
    }
    project.modules[0] = std::move(output);
}

core::Project make_project() {
    core::Project project;
    require_output(project);
    if (const auto* type = find_module_type("Generator")) {
        auto generator = make_module(*type);
        generator.x = 320;
        generator.y = 512;
        if (const auto slot = core::add_module(project, std::move(generator))) {
            core::connect(project, *slot, 0);
        }
    }
    auto pattern = core::make_pattern(4, 32);
    pattern.icon = core::make_icon(0);
    core::add_pattern(project, std::move(pattern), 0, 0);
    return project;
}

} // namespace tracker::editor
