#include "engine/module_factory.h"

#include "engine/metamodule.h"
#include "modules/registry.h"

#include <algorithm>
#include <vector>

namespace tracker::engine {

std::unique_ptr<modules::Module> create_module(std::string_view type) {
    if (type == MetaModule::static_descriptor.sunvox_type) {
        return std::make_unique<MetaModule>();
    }
    return modules::create_from_sunvox_type(type);
}

std::span<const std::string_view> module_types() {
    static const auto types = [] {
        const auto simple = modules::sunvox_types();
        std::vector<std::string_view> all(simple.begin(), simple.end());
        const auto type = MetaModule::static_descriptor.sunvox_type;
        all.insert(std::ranges::lower_bound(all, type), type);
        return all;
    }();
    return types;
}

} // namespace tracker::engine
