#pragma once

#include "modules/basic_module.h"
#include "modules/dsp.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace tracker::modules {

/// Plays an OGG file that the song contains. load_data() decodes all of it.
class VorbisPlayer final : public BasicModule<VorbisPlayer, 8> {
public:
    static constexpr Descriptor static_descriptor{
        .id = "vorbis_player",
        .name = "Vorbis player",
        .sunvox_type = "Vorbis player",
        .version = 1,
        .category = Category::synth,
        .audio_inputs = 0,
        .audio_outputs = 2,
        .accepts_notes = true,
    };

    enum Controller : std::uint8_t {
        volume,
        original_speed,
        finetune,
        transpose,
        interpolation,
        polyphony,
        repeat,
        ignore_note_off,
        controller_count
    };

    static constexpr std::size_t max_voices = 4;
    static constexpr std::uint32_t file_block = 0; ///< The whole OGG file.

    static const std::array<ControllerInfo, controller_count> controller_info;

    void load_data(std::span<const DataBlock> blocks, std::vector<std::string>& issues) override;
    void prepare(const PrepareInfo& info) override;
    [[nodiscard]] unsigned process(const ProcessArgs& args) noexcept override;

private:
    struct Voice {
        NoteId note = 0;
        bool playing = false;
        std::int32_t velocity = 0;
        std::int32_t pitch = 0;    ///< With the tuning that the module had when it was set.
        std::int64_t position = 0; ///< In the file, with 16 fractional bits.
        std::int64_t step = 0;
        SmoothValue gain; ///< Unity is the product of both unity volumes.
    };

    void handle(const Event& event) noexcept;
    void set_step(Voice& voice) const noexcept;
    [[nodiscard]] std::int32_t tuned(std::int32_t pitch) const noexcept;
    void render(Voice& voice, std::span<float* const> outputs, std::uint32_t frames) noexcept;

    PrepareInfo info_;
    VoicePool<Voice, max_voices> voices_;
    std::vector<std::int16_t> values_of_file_; ///< Interleaved.
    std::size_t channels_ = 1;
    std::int64_t length_ = 0; ///< Frames.
    std::uint32_t file_rate_ = 44100;
};

} // namespace tracker::modules
