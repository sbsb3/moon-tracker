#include "core/history.h"
#include "tests/project_example.h"
#include "tests/random_edits.h"

#include <doctest/doctest.h>

#include <ostream> // doctest prints strings with it.
#include <random>
#include <string>
#include <vector>

using namespace tracker;
using core::History;

namespace {

core::Project with_bpm(const History& history, std::int32_t bpm) {
    auto project = *history.project();
    project.bpm = bpm;
    return project;
}

} // namespace

TEST_CASE("undo restores every field") {
    // The example uses everything that a project can hold, and an empty one nothing.
    const auto example = tests::project_v1();
    History history{core::Project{}};
    REQUIRE(history.commit(example, "All"));
    CHECK((*history.project() == example));
    REQUIRE(history.undo());
    CHECK((*history.project() == core::Project{}));
    REQUIRE(history.redo());
    CHECK((*history.project() == example));
}

TEST_CASE("undo restores every field of a module whose data stays") {
    const auto example = tests::project_v1();
    auto changed = example;
    for (auto& module : changed.modules) {
        if (module) {
            const auto data = module->data;
            module = core::Module{};
            module->data = data;
        }
    }
    History history(example);
    REQUIRE(history.commit(changed, "Reset"));
    REQUIRE(history.undo());
    CHECK((*history.project() == example));
    REQUIRE(history.redo());
    CHECK((*history.project() == changed));
}

TEST_CASE("random edits can all be undone and redone") {
    std::mt19937 random(7);
    History history(tests::project_v1());
    std::vector<core::Project> versions{*history.project()};
    for (int i = 0; i < 400; ++i) {
        auto next = *history.project();
        tests::edit_randomly(next, random);
        if (history.commit(next, "Edit")) {
            versions.push_back(next);
        }
    }
    REQUIRE(versions.size() > 200);
    for (std::size_t i = versions.size() - 1; i-- > 0;) {
        REQUIRE(history.undo());
        REQUIRE((*history.project() == versions[i]));
    }
    CHECK_FALSE(history.undo());
    for (std::size_t i = 1; i < versions.size(); ++i) {
        REQUIRE(history.redo());
        REQUIRE((*history.project() == versions[i]));
    }
    CHECK_FALSE(history.redo());
}

TEST_CASE("edits with the same key are one step") {
    History history{core::Project{}};
    CHECK_FALSE(history.commit(*history.project(), "Nothing"));
    const auto first = history.version();
    CHECK(history.commit(with_bpm(history, 100), "Tempo", "bpm"));
    CHECK(history.commit(with_bpm(history, 101), "Tempo", "bpm"));
    CHECK_FALSE(history.commit(with_bpm(history, 101), "Tempo", "bpm"));
    history.end_merge();
    CHECK(history.commit(with_bpm(history, 102), "Tempo", "bpm"));
    CHECK(history.undo());
    CHECK(history.project()->bpm == 101);
    CHECK(history.undo());
    CHECK(history.project()->bpm == 125);
    CHECK(history.version() == first);
    CHECK(history.undo_name() == nullptr);
    REQUIRE(history.redo_name() != nullptr);
    CHECK(*history.redo_name() == "Tempo");

    SUBCASE("another edit removes what could be redone") {
        CHECK(history.commit(with_bpm(history, 90), "Slower"));
        CHECK_FALSE(history.redo());
    }
    SUBCASE("edits that cancel each other out leave no step") {
        CHECK(history.commit(with_bpm(history, 90), "Tempo", "bpm"));
        CHECK(history.commit(with_bpm(history, 125), "Tempo", "bpm"));
        CHECK(history.version() == first);
        CHECK(history.undo_name() == nullptr);
    }
}

TEST_CASE("the history has limits") {
    History history(core::Project{}, {.steps = 3, .bytes = 1U << 20U});
    for (int i = 0; i < 10; ++i) {
        history.commit(with_bpm(history, 200 + i), "Tempo");
    }
    int undone = 0;
    while (history.undo()) {
        ++undone;
    }
    CHECK(undone == 3);
    CHECK(history.project()->bpm == 206);

    auto large = *history.project();
    large.modules.emplace_back(core::Module{});
    large.modules[0]->data = {{0, std::vector<std::byte>(2U << 20U), {}, {}}};
    history.commit(large, "Load");
    CHECK(history.undo_name() != nullptr); // The newest step stays, whatever its size.
    history.commit(with_bpm(history, 77), "Tempo");
    CHECK(history.undo());
    CHECK_FALSE(history.undo()); // The large one had to go.
}
