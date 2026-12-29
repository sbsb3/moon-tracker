#pragma once

#include "core/project.h"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace tracker::editor {

/// The songs inside MetaModules that are open for editing, each inside the one before it.
///
/// The outermost song isn't a part of it: it belongs to a history, and every change of a song
/// inside becomes a change of the outermost one. So there is a single history for all of them.
class SongStack {
public:
    [[nodiscard]] bool empty() const noexcept { return levels_.empty(); }
    [[nodiscard]] std::size_t depth() const noexcept { return levels_.size(); }
    /// The slot of the MetaModule that a level is in, in the song around it.
    [[nodiscard]] std::size_t slot(std::size_t level) const { return levels_[level].slot; }
    [[nodiscard]] const std::shared_ptr<const core::Project>& song(std::size_t level) const {
        return levels_[level].song;
    }
    /// The innermost song. There must be one.
    [[nodiscard]] const std::shared_ptr<const core::Project>& song() const {
        return levels_.back().song;
    }

    /// Opens the song in a module of `around`, which is the innermost song, or the outermost one if
    /// none is open. Returns why it isn't possible, or nothing.
    [[nodiscard]] std::string open(const core::Project& around, std::size_t slot);
    /// Goes back to the song around the innermost one.
    void close() { levels_.pop_back(); }
    void clear() noexcept { levels_.clear(); }

    /// Reads the songs again, after `outermost` has changed. Closes those that are gone.
    void reload(const core::Project& outermost);
    /// Replaces the innermost song, also in `outermost`. Returns why it isn't possible, or nothing.
    /// Neither has changed then.
    [[nodiscard]] std::string store(core::Project& outermost, core::Project next);

private:
    struct Level {
        std::size_t slot = 0;
        std::shared_ptr<const core::Project> song;
    };

    std::vector<Level> levels_;
};

} // namespace tracker::editor
