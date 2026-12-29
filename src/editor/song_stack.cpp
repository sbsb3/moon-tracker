#include "editor/song_stack.h"

#include "core/metamodule.h"
#include "editor/metamodule.h"

#include <cstdint>
#include <optional>
#include <utility>

namespace tracker::editor {

std::string SongStack::open(const core::Project& around, std::size_t slot) {
    if (!around.has_module(static_cast<std::int64_t>(slot)) ||
        around.modules[slot]->type != core::metamodule::type) {
        return "Only a MetaModule has a song inside";
    }
    // This one, those around it, and the outermost.
    if (levels_.size() + 2 > core::metamodule::max_songs) {
        return "Too many songs are inside each other. This one is silent";
    }
    auto song = open_song_inside(*around.modules[slot]);
    if (!song) {
        return "The song inside can't be read";
    }
    levels_.push_back({slot, std::make_shared<const core::Project>(std::move(*song))});
    return {};
}

void SongStack::reload(const core::Project& outermost) {
    const auto before = std::exchange(levels_, {});
    for (const auto& level : before) {
        if (!open(empty() ? outermost : *song(), level.slot).empty()) {
            return;
        }
    }
}

std::string SongStack::store(core::Project& outermost, core::Project next) {
    std::vector<std::shared_ptr<const core::Project>> songs(levels_.size());
    std::optional<core::Module> module;
    for (std::size_t level = levels_.size(); level-- > 0;) {
        const auto slot = levels_[level].slot;
        const auto& around = level > 0 ? *levels_[level - 1].song : outermost;
        module = around.modules[slot];
        if (auto error = store_song_inside(*module, next); !error.empty()) {
            return error;
        }
        songs[level] = std::make_shared<const core::Project>(std::move(next));
        if (level > 0) {
            next = around;
            next.modules[slot] = std::move(module);
        }
    }
    if (!levels_.empty()) {
        outermost.modules[levels_.front().slot] = std::move(module);
    }
    for (std::size_t level = 0; level < levels_.size(); ++level) {
        levels_[level].song = std::move(songs[level]);
    }
    return {};
}

} // namespace tracker::editor
