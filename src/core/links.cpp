#include "core/links.h"

#include <algorithm>
#include <string_view>
#include <tuple>

namespace tracker::core {

namespace {

constexpr std::string_view feedback_type = "Feedback";

} // namespace

std::int32_t link_target(const Module& to, std::size_t input) noexcept {
    return input < to.input_targets.size() ? to.input_targets[input] : 0;
}

std::vector<OutputLink> output_links(const Project& project) {
    constexpr auto unknown = static_cast<std::uint32_t>(max_port) + 1;
    std::vector<OutputLink> links;
    const auto add_inputs = [&](std::size_t to) {
        if (!project.modules[to]) {
            return;
        }
        const auto& module = *project.modules[to];
        for (std::size_t i = 0; i < module.inputs.size(); ++i) {
            if (!project.has_module(module.inputs[i])) {
                continue;
            }
            // SunVox leaves the ports out if all of them are 0.
            const auto port = i < module.input_ports.size() ? module.input_ports[i] : 0;
            links.push_back(
                {static_cast<std::uint32_t>(module.inputs[i]), static_cast<std::uint32_t>(to),
                 port < 0 || port > max_port ? unknown : static_cast<std::uint32_t>(port), i,
                 link_target(module, i)});
        }
    };
    // The output comes last. Files from before there were ports count on this order.
    for (std::size_t to = 1; to < project.modules.size(); ++to) {
        add_inputs(to);
    }
    if (!project.modules.empty()) {
        add_inputs(0);
    }
    const auto by_port = [](const OutputLink& a, const OutputLink& b) {
        return std::tie(a.from, a.port) < std::tie(b.from, b.port);
    };
    std::stable_sort(links.begin(), links.end(), by_port);

    std::vector<OutputLink> waiting;
    for (auto first = links.begin(); first != links.end();) {
        const auto end = std::find_if(first, links.end(),
                                      [&](const auto& link) { return link.from != first->from; });
        // The first link that claims a port gets it. The others take what is free, in order.
        waiting.clear();
        auto kept = first;
        for (auto link = first; link != end; ++link) {
            if (link->port == unknown || (kept != first && (kept - 1)->port == link->port)) {
                waiting.push_back(*link);
            } else {
                *kept++ = *link;
            }
        }
        const auto claimed_end = kept;
        auto claimed = first;
        std::uint32_t port = 0;
        for (auto link : waiting) {
            for (; claimed != claimed_end && claimed->port == port; ++claimed) {
                ++port;
            }
            link.port = port++;
            *kept++ = link;
        }
        std::sort(first, end, by_port);
        first = end;
    }
    return links;
}

bool delays_sound(const Module& from, const Module& to) {
    return from.type == feedback_type && to.type == feedback_type;
}

bool starts_delay(const Project& project, std::size_t slot) {
    if (!project.has_module(static_cast<std::int64_t>(slot))) {
        return false;
    }
    const auto& module = *project.modules[slot];
    if (module.type != feedback_type) {
        return false;
    }
    for (std::size_t i = 0; i < module.inputs.size(); ++i) {
        const auto input = module.inputs[i];
        if (project.has_module(input) && link_target(module, i) == 0 &&
            delays_sound(*project.modules[static_cast<std::size_t>(input)], module)) {
            return false;
        }
    }
    return true;
}

void fix_ports(Project& project, std::size_t from) {
    for (const auto& link : output_links(project)) {
        if (link.from == from) {
            auto& module = *project.modules[link.to];
            if (module.input_ports.size() < module.inputs.size()) {
                module.input_ports.resize(module.inputs.size());
            }
            module.input_ports[link.input] = static_cast<std::int32_t>(link.port);
        }
    }
}

} // namespace tracker::core
