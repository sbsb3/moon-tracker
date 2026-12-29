#include "engine/graph.h"

#include "core/links.h"

#include <limits>

namespace tracker::engine {

namespace {

constexpr std::uint32_t unvisited = std::numeric_limits<std::uint32_t>::max();
constexpr std::uint32_t in_progress = unvisited - 1;

struct Visit {
    std::uint32_t slot = 0;
    std::size_t next_link = 0;
    std::vector<std::uint32_t> sources; ///< Slots; become node numbers when the visit ends.
    std::vector<std::uint32_t> places;  ///< Of the sources among the links.
};

} // namespace

RenderPlan RenderPlan::compile(const core::Project& project) {
    RenderPlan plan;
    if (!project.has_module(0)) {
        return plan;
    }
    // A depth-first walk from the output. It keeps its own stack, because a file can chain more
    // modules than the call stack holds.
    std::vector<std::uint32_t> node_of(project.modules.size(), unvisited);
    std::vector<Visit> stack;
    // Modules behind a link that delays the sound. They may depend on the one that it leads to, so
    // they get their turn when nothing else is open. Only the output has to come after them.
    std::vector<std::uint32_t> waiting;
    std::vector<std::uint32_t> delayed_sources(project.modules.size(), unvisited);
    const auto enter = [&](std::uint32_t slot) {
        node_of[slot] = in_progress;
        stack.push_back({slot, 0, {}, {}});
    };
    // Modules that play a MIDI device are needed even if nobody hears them here.
    for (std::uint32_t slot = 1; slot < project.modules.size(); ++slot) {
        if (project.has_module(slot) && !project.modules[slot]->midi_output.port.empty()) {
            waiting.push_back(slot);
        }
    }
    enter(0);
    while (!stack.empty()) {
        auto& visit = stack.back();
        const auto& module = *project.modules[visit.slot];
        const auto& links = module.inputs;
        if (visit.next_link == links.size()) {
            if (stack.size() == 1 && !waiting.empty()) {
                const auto slot = waiting.back();
                waiting.pop_back();
                if (node_of[slot] == unvisited) {
                    enter(slot);
                }
                continue;
            }
            Node node{.slot = visit.slot,
                      .first_input = plan.inputs_.size(),
                      .input_count = visit.sources.size(),
                      .delayed = core::starts_delay(project, visit.slot),
                      .gets_delayed = delayed_sources[visit.slot] != unvisited};
            for (const auto source : visit.sources) {
                plan.inputs_.push_back(node_of[source]);
            }
            plan.input_links_.insert(plan.input_links_.end(), visit.places.begin(),
                                     visit.places.end());
            node_of[visit.slot] = static_cast<std::uint32_t>(plan.nodes_.size());
            plan.nodes_.push_back(node);
            stack.pop_back();
            continue;
        }
        const auto link = links[visit.next_link++];
        if (!project.has_module(link)) {
            continue;
        }
        const auto source = static_cast<std::uint32_t>(link);
        const auto target = core::link_target(module, visit.next_link - 1);
        if (!core::valid_target(target)) {
            continue;
        }
        if (target == 0 && core::delays_sound(*project.modules[source], module)) {
            // Only the first one is heard, as in SunVox.
            if (delayed_sources[visit.slot] == unvisited) {
                delayed_sources[visit.slot] = source;
                waiting.push_back(source);
            }
            continue;
        }
        if (node_of[source] == in_progress) {
            ++plan.dropped_links_;
            continue;
        }
        if (target == 0) { // Otherwise it comes earlier, but no sound arrives.
            visit.sources.push_back(source);
            visit.places.push_back(static_cast<std::uint32_t>(visit.next_link - 1));
        }
        if (node_of[source] == unvisited) {
            enter(source); // Invalidates `visit`.
        }
    }
    for (auto& node : plan.nodes_) {
        // One that gets delayed sound itself has none to give.
        if (node.gets_delayed && core::starts_delay(project, delayed_sources[node.slot])) {
            node.delayed_input = node_of[delayed_sources[node.slot]];
        }
    }
    for (const auto& link : core::output_links(project)) {
        const auto from = node_of[link.from];
        const auto to = node_of[link.to];
        // Receivers come later. A link back is one of those that were dropped, or delays the sound.
        if (from == unvisited || (to != unvisited && to <= from) ||
            !core::valid_target(link.target)) {
            continue;
        }
        auto& node = plan.nodes_[from];
        if (node.output_count++ == 0) {
            node.first_output = plan.outputs_.size(); // Links are sorted by where they come from.
            node.first_note_port = plan.note_ports_.size();
        }
        plan.outputs_.push_back({link.port, to == unvisited ? Output::not_rendered : to,
                                 static_cast<std::uint8_t>(link.target)});
        if (link.target == 0) {
            ++node.note_port_count;
            plan.note_ports_.push_back(link.port);
        }
    }
    return plan;
}

} // namespace tracker::engine
