#pragma once

#include "core/project.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tracker::core {

namespace detail {
template <typename T> struct Change {
    std::size_t slot = 0;
    T before;
    T after;
};
} // namespace detail

/// The versions of a project, for undo and redo.
///
/// Every version is immutable and can be shared with other threads. A step holds only the pattern
/// and module slots that it changed, and a module's data only if the data changed.
class History {
public:
    struct Limits {
        std::size_t steps = 1000;
        std::size_t bytes = std::size_t{1} << 28U; ///< Roughly. The newest step always stays.
    };

    explicit History(Project project) : History(std::move(project), Limits{}) {}
    History(Project project, Limits limits);

    [[nodiscard]] const std::shared_ptr<const Project>& project() const noexcept {
        return project_;
    }

    /// Makes an edited version the current one. Successive edits with the same key in `merge`
    /// become one step, until end_merge(); so do the many small changes of a moving slider.
    /// False if nothing changed.
    bool commit(Project next, std::string name, std::string_view merge = {});
    void end_merge() noexcept;

    bool undo();
    bool redo();
    /// The name of the step that undo() or redo() would take; null if there is none.
    [[nodiscard]] const std::string* undo_name() const noexcept;
    [[nodiscard]] const std::string* redo_name() const noexcept;

    /// Identifies the current version: the same number always means the same contents.
    [[nodiscard]] std::uint64_t version() const noexcept { return version_; }

private:
    template <typename T> using Change = detail::Change<T>;

    struct ModuleChange : Change<std::optional<Module>> {
        bool same_data = false; ///< Neither side holds the data then.
    };

    struct Step {
        std::string name;
        std::uint64_t version_before = 0;
        std::uint64_t version_after = 0;
        /// Everything but patterns and modules, if any of it changed.
        std::optional<Change<Project>> header{};
        std::size_t patterns_before = 0;
        std::size_t patterns_after = 0;
        std::size_t modules_before = 0;
        std::size_t modules_after = 0;
        std::vector<Change<PatternSlot>> patterns;
        std::vector<ModuleChange> modules;
        std::size_t bytes = 0;

        [[nodiscard]] bool empty() const noexcept;
    };

    [[nodiscard]] static Step compare(const Project& before, const Project& after);
    void apply(const Step& step, bool forward);
    void trim();

    Limits limits_;
    std::shared_ptr<const Project> project_;
    std::vector<Step> steps_;
    std::size_t done_ = 0; ///< Steps before this one are part of the current version.
    std::uint64_t version_ = 0;
    std::uint64_t last_version_ = 0;
    std::string merge_;
    std::shared_ptr<const Project> merge_base_; ///< The version before the step that may grow.
};

} // namespace tracker::core
