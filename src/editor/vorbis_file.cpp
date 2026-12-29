#include "editor/vorbis_file.h"

#include "editor/module_types.h"
#include "formats/ogg_reader.h"
#include "modules/vorbis_player.h"

#include <algorithm>
#include <cmath>

namespace tracker::editor {

namespace {

using modules::VorbisPlayer;

/// Frames per second that C-5 plays without any tuning.
constexpr double untuned_rate = 16726.0;

} // namespace

std::string write_vorbis_file(core::Module& module, std::span<const std::byte> file) {
    const auto type = module.type == vorbis_player_type ? module_type_of(module) : std::nullopt;
    if (!type) {
        return "this isn't a Vorbis player";
    }
    const auto sound = formats::read_ogg(file);
    if (!sound.value) {
        return sound.error;
    }
    // As SunVox does. Two units of the finetune are the smallest step that can be heard.
    const double semitones = 12.0 * std::log2(sound.value->sample_rate / untuned_rate);
    const double whole = std::floor(semitones);
    const auto set = [&](std::size_t number, double value) {
        const auto& info = type->controllers[number];
        set_controller(module, *type, info,
                       static_cast<std::int32_t>(std::clamp<double>(value, info.min, info.max)));
    };
    set(VorbisPlayer::finetune, std::round((semitones - whole) * 64.0) * 2.0);
    set(VorbisPlayer::transpose, type->controllers[VorbisPlayer::transpose].zero + whole);

    std::erase_if(module.data, [](const core::ModuleData& data) {
        return data.index == VorbisPlayer::file_block;
    });
    module.data.insert(module.data.begin(),
                       {VorbisPlayer::file_block, {file.begin(), file.end()}, {}, {}});
    module.data_slots = std::max(module.data_slots, VorbisPlayer::file_block + 1);
    return {};
}

std::span<const std::byte> vorbis_file(const core::Module& module) {
    // The last block with a number counts.
    const auto found = std::find_if(module.data.rbegin(), module.data.rend(), [](const auto& data) {
        return data.index == VorbisPlayer::file_block;
    });
    return found == module.data.rend() ? std::span<const std::byte>() : found->bytes;
}

} // namespace tracker::editor
