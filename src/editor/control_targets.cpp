#include "editor/control_targets.h"

#include "modules/basic_module.h"
#include "modules/multictl.h"

#include <algorithm>
#include <span>

namespace tracker::editor {

namespace {

constexpr std::size_t count = modules::MultiCtl::max_targets;
constexpr std::size_t target_size = 32; ///< Eight numbers. The other four are kept.
constexpr std::size_t controller_offset = 8;
constexpr std::size_t flags_offset = 12;

const core::ModuleData* find(const core::Module& module) {
    const auto data = std::find_if(module.data.rbegin(), module.data.rend(),
                                   [](const auto& block) { return block.index == 0; });
    return data == module.data.rend() ? nullptr : &*data;
}

void write_u32(std::vector<std::byte>& bytes, std::size_t offset, std::uint32_t value) {
    for (std::size_t i = 0; i < 4; ++i) {
        bytes[offset + i] = static_cast<std::byte>(value >> 8 * i & 0xFFU);
    }
}

} // namespace

std::vector<ControlTarget> read_targets(const core::Module& module) {
    std::vector<ControlTarget> targets(count);
    const auto* data = find(module);
    std::uint32_t port = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const auto start = i * target_size;
        const bool stored = data != nullptr && data->bytes.size() >= start + target_size;
        const auto number = [&](std::size_t offset) {
            return modules::read_u32(data->bytes, start + offset);
        };
        if (i > 0 && (!stored || (number(flags_offset) & 1U) == 0)) {
            ++port;
        }
        targets[i].port = port;
        if (stored) {
            const auto level = [&](std::size_t offset) {
                return static_cast<std::int32_t>(std::min<std::uint32_t>(
                    number(offset), static_cast<std::uint32_t>(modules::automation_max)));
            };
            targets[i].min = level(0);
            targets[i].max = level(4);
            const auto controller = number(controller_offset);
            targets[i].controller = controller <= 255 ? static_cast<std::int32_t>(controller) : 0;
        }
    }
    return targets;
}

bool write_target(core::Module& module, std::size_t number, const ControlTarget& target) {
    if (number >= count) {
        return false;
    }
    const auto* found = find(module);
    if (found == nullptr) {
        module.data.push_back({0, {}, std::nullopt, std::nullopt});
        module.data_slots = std::max(module.data_slots, 1U);
        found = &module.data.back();
    }
    auto& bytes = module.data[static_cast<std::size_t>(found - module.data.data())].bytes;
    for (auto i = bytes.size() / target_size; i < count; ++i) {
        bytes.resize((i + 1) * target_size);
        std::fill(bytes.begin() + static_cast<std::ptrdiff_t>(i * target_size), bytes.end(),
                  std::byte{0});
        write_u32(bytes, i * target_size + 4, static_cast<std::uint32_t>(modules::automation_max));
    }
    const auto start = number * target_size;
    const auto level = [](std::int32_t value) {
        return static_cast<std::uint32_t>(std::clamp(value, 0, modules::automation_max));
    };
    write_u32(bytes, start, level(target.min));
    write_u32(bytes, start + 4, level(target.max));
    write_u32(bytes, start + controller_offset,
              static_cast<std::uint32_t>(std::clamp(target.controller, 0, 255)));
    return true;
}

} // namespace tracker::editor
