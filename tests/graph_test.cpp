#include "engine/graph.h"
#include "tests/song_writer.h"

#include <doctest/doctest.h>

#include <vector>

using namespace tracker;
using tests::make_generator;
using tests::make_output;

namespace {

core::Project linked(std::vector<std::vector<std::int32_t>> inputs) {
    core::Project project;
    for (auto& links : inputs) {
        project.modules.emplace_back(project.modules.empty()
                                         ? make_output(std::move(links))
                                         : make_generator({}, std::move(links)));
    }
    return project;
}

std::vector<std::uint32_t> slots(const engine::RenderPlan& plan) {
    std::vector<std::uint32_t> result;
    for (const auto& node : plan.nodes()) {
        result.push_back(node.slot);
    }
    return result;
}

} // namespace

TEST_CASE("a render plan puts sources before the modules they feed") {
    const auto plan = engine::RenderPlan::compile(linked({{1, 2}, {3}, {3, 1}, {}, {3}}));
    CHECK(slots(plan) == std::vector<std::uint32_t>{3, 1, 2, 0}); // 4 doesn't reach the output.
    CHECK(plan.dropped_links() == 0);
    const auto& output = plan.nodes().back();
    REQUIRE(plan.inputs(output).size() == 2);
    CHECK(plan.inputs(output)[0] == 1);
    CHECK(plan.inputs(output)[1] == 2);
    CHECK(plan.inputs(plan.nodes()[2])[0] == 0);
    CHECK(plan.inputs(plan.nodes()[0]).empty());
}

TEST_CASE("a render plan drops links that close a loop") {
    const auto plan = engine::RenderPlan::compile(linked({{1, 0}, {2, 1}, {1}}));
    CHECK(slots(plan) == std::vector<std::uint32_t>{2, 1, 0});
    CHECK(plan.dropped_links() == 3);
}

TEST_CASE("a link to a controller gives an order, but no sound") {
    // 2 moves two controllers of 1, and leads to it as a whole too.
    auto project = linked({{1}, {2, 2, 3, 2}, {}, {}});
    project.modules[1]->input_targets = {7, 0, 1000, 8};
    const auto plan = engine::RenderPlan::compile(project);
    CHECK(slots(plan) == std::vector<std::uint32_t>{2, 1, 0}); // No controller has number 1000.
    REQUIRE(plan.inputs(plan.nodes()[1]).size() == 1);
    CHECK(plan.input_links(plan.nodes()[1])[0] == 1);
    REQUIRE(plan.outputs(0).size() == 3);
    CHECK(plan.outputs(0)[0].controller == 7);
    CHECK(plan.outputs(0)[1].controller == 0);
    CHECK(plan.outputs(0)[2].controller == 8);
    REQUIRE(plan.note_ports(0).size() == 1);
    CHECK(plan.note_ports(0)[0] == 1);
    CHECK(plan.note_ports(1).size() == 1);

    // Between Feedback modules, values don't wait.
    for (const std::size_t slot : {1U, 2U}) {
        project.modules[slot]->type = "Feedback";
    }
    project.modules[1]->input_targets = {7, 7, 7, 7};
    const auto direct = engine::RenderPlan::compile(project);
    CHECK(slots(direct) == std::vector<std::uint32_t>{2, 3, 1, 0});
    CHECK_FALSE(direct.nodes()[2].gets_delayed);
}

TEST_CASE("a render plan has no order for the links between Feedback modules") {
    // 1 leads to the output and to 2, and gets the sound of 2 back by way of 3.
    auto project = linked({{1}, {4, 3}, {1}, {2}, {}, {3}});
    for (const std::size_t slot : {2U, 3U, 5U}) {
        project.modules[slot]->type = "Feedback";
    }
    const auto plan = engine::RenderPlan::compile(project);
    CHECK(slots(plan) == std::vector<std::uint32_t>{4, 3, 1, 2, 0});
    CHECK(plan.dropped_links() == 0);
    const auto& start = plan.nodes()[3];
    CHECK(start.delayed);
    CHECK_FALSE(start.gets_delayed);
    const auto& end = plan.nodes()[1];
    CHECK_FALSE(end.delayed);
    CHECK(end.gets_delayed);
    CHECK(end.delayed_input == 3);
    CHECK(plan.inputs(end).empty());

    // A third one in the row gets nothing, because the second has no sound to delay.
    project.modules[0]->inputs = {5};
    const auto row = engine::RenderPlan::compile(project);
    REQUIRE(slots(row).front() == 5);
    CHECK(row.nodes().front().gets_delayed);
    CHECK(row.nodes().front().delayed_input == engine::RenderPlan::no_node);

    // Two that lead to each other don't hold up anything.
    project.modules[0]->inputs = {2};
    project.modules[2]->inputs = {3};
    CHECK(engine::RenderPlan::compile(project).nodes().size() == 3);
    // A single one doesn't allow a loop.
    CHECK(engine::RenderPlan::compile([] {
              auto single = linked({{1}, {2}, {1}});
              single.modules[2]->type = "Feedback";
              return single;
          }())
              .dropped_links() == 1);
}

TEST_CASE("a render plan ignores unused and missing links") {
    auto project = linked({{-1, 9, 2, 1, -7}, {}, {}});
    project.modules[2].reset();
    CHECK(slots(engine::RenderPlan::compile(project)) == std::vector<std::uint32_t>{1, 0});
    project.modules[0].reset();
    CHECK(engine::RenderPlan::compile(project).nodes().empty());
    CHECK(engine::RenderPlan::compile({}).nodes().empty());
}

TEST_CASE("a render plan handles very long chains") {
    constexpr std::int32_t count = 60000;
    std::vector<std::vector<std::int32_t>> inputs;
    for (std::int32_t i = 1; i < count; ++i) {
        inputs.push_back({i});
    }
    inputs.emplace_back();
    const auto plan = engine::RenderPlan::compile(linked(std::move(inputs)));
    CHECK(plan.nodes().size() == count);
    CHECK(plan.nodes().front().slot == count - 1);
}
