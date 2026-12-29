#include "core/metamodule.h"

namespace tracker::core::metamodule {

const ModuleData* find_song(const Module& module) noexcept {
    if (module.type != type) {
        return nullptr;
    }
    // The last block with a number counts.
    for (auto data = module.data.rbegin(); data != module.data.rend(); ++data) {
        if (data->index == song_block) {
            return data->bytes.empty() ? nullptr : &*data;
        }
    }
    return nullptr;
}

} // namespace tracker::core::metamodule
