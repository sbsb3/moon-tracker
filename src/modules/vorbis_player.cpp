// Written from the SunVox manual and from what SunVox 2.1.4d does; see docs/vorbis-player.md.

#include "modules/vorbis_player.h"

#include "formats/ogg_reader.h"
#include "modules/frequency.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace tracker::modules {

namespace {

constexpr std::int64_t one = 65536; ///< A frame, in units of the position.
constexpr std::int32_t no_transpose = 128;
constexpr float unity_gain = 65536.0F; ///< Volume times velocity, each of which has 256.

} // namespace

constinit const std::array<ControllerInfo, VorbisPlayer::controller_count>
    VorbisPlayer::controller_info{{
        {"volume", "Volume", "", 0, 512, 256, Scaling::level, Scope::module, 1},
        {"original_speed", "Original speed", "off/on", 0, 1, 1, Scaling::numeric, Scope::module, 2},
        {"finetune", "Finetune", "", -128, 128, 0, Scaling::level, Scope::module, 3},
        {.id = "transpose",
         .name = "Transpose",
         .unit = "semitones",
         .max = 256,
         .initial = no_transpose,
         .scaling = Scaling::numeric,
         .sunvox_number = 4,
         .zero = no_transpose},
        {"interpolation", "Interpolation", "off/on", 0, 1, 1, Scaling::numeric, Scope::module, 5},
        {"polyphony", "Polyphony", "voices", 1, 4, 1, Scaling::numeric, Scope::module, 6},
        {"repeat", "Repeat", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 7},
        {"ignore_note_off", "Ignore note off", "off/on", 0, 1, 0, Scaling::numeric, Scope::module,
         8},
    }};

void VorbisPlayer::load_data(std::span<const DataBlock> blocks, std::vector<std::string>& issues) {
    values_of_file_.clear();
    channels_ = 1;
    length_ = 0;
    const auto file = find_data(blocks, file_block);
    if (file.empty()) {
        return; // A new one has no file yet.
    }
    const auto result = formats::read_ogg(file);
    if (!result.value) {
        issues.push_back(std::format("{}; it stays silent", result.error));
        return;
    }
    const auto& sound = *result.value;
    channels_ = sound.channels;
    file_rate_ = sound.sample_rate;
    length_ = static_cast<std::int64_t>(sound.frames());
    // 16 bits, as in SunVox, take half the memory.
    values_of_file_.reserve(sound.values.size());
    for (const float value : sound.values) {
        values_of_file_.push_back(static_cast<std::int16_t>(
            std::clamp(std::round(value * 32768.0F), -32768.0F, 32767.0F)));
    }
}

void VorbisPlayer::prepare(const PrepareInfo& info) {
    info_ = info;
    voices_.reset();
}

unsigned VorbisPlayer::process(const ProcessArgs& args) noexcept {
    bool audible = false;
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) {
            const auto outputs = std::span(segment.outputs).first(channels_);
            for (auto* output : outputs) {
                std::fill_n(output, segment.frames, 0.0F);
            }
            for (auto& voice : voices_.first(values_[polyphony])) {
                if (voice.playing) {
                    render(voice, outputs, segment.frames);
                    audible = true;
                }
            }
        });
    return audible ? static_cast<unsigned>(channels_) : 0;
}

void VorbisPlayer::set_step(Voice& voice) const noexcept {
    if (values_[original_speed] != 0) {
        voice.step = file_rate_ * one / info_.sample_rate;
        return;
    }
    voice.step = static_cast<std::int64_t>(phase_step(voice.pitch, info_.sample_rate));
}

std::int32_t VorbisPlayer::tuned(std::int32_t pitch) const noexcept {
    return pitch - values_[finetune] / 2 * 4 - (values_[transpose] - no_transpose) * 256;
}

void VorbisPlayer::handle(const Event& event) noexcept {
    switch (event.type) {
    case EventType::note_on: {
        if (length_ == 0) {
            break;
        }
        auto& voice = voices_.next_within(static_cast<std::size_t>(values_[polyphony]));
        voice = {};
        voice.note = event.note;
        voice.playing = true;
        voice.velocity = event.velocity;
        voice.pitch = tuned(event.value);
        voice.gain.set(values_[volume] * voice.velocity, 0);
        set_step(voice);
        break;
    }
    case EventType::note_off:
        if (auto* voice = voices_.find(event.note); voice && values_[ignore_note_off] == 0) {
            voice->playing = false;
        }
        break;
    case EventType::pitch:
        if (auto* voice = voices_.find(event.note)) {
            voice->pitch = tuned(event.value);
            set_step(*voice);
        }
        break;
    case EventType::velocity:
        if (auto* voice = voices_.find(event.note)) {
            voice->velocity = event.velocity;
            voice->gain.set(values_[volume] * voice->velocity, info_.smoothing_frames);
        }
        break;
    case EventType::sample_offset:
    case EventType::relative_offset:
        if (auto* voice = voices_.find(event.note)) {
            const std::int64_t frame = event.type == EventType::sample_offset
                                           ? event.value
                                           : length_ * event.value / automation_max;
            // Beyond the end, a sound that repeats begins anew, and any other one ends.
            const bool restarted = frame >= length_ && values_[repeat] != 0;
            voice->position = restarted ? 0 : std::clamp<std::int64_t>(frame, 0, length_) * one;
        }
        break;
    case EventType::controller:
        set_controller(event.controller, event.value);
        for (auto& voice : voices_.all()) {
            voice.gain.set(values_[volume] * voice.velocity, info_.smoothing_frames);
            set_step(voice);
        }
        break;
    case EventType::all_notes_off: // Isn't ignored.
    case EventType::stop:
        for (auto& voice : voices_.all()) {
            voice.playing = false;
        }
        break;
    case EventType::voice_controller:
        break;
    }
}

void VorbisPlayer::render(Voice& voice, std::span<float* const> outputs,
                          std::uint32_t frames) noexcept {
    const bool repeated = values_[repeat] != 0;
    // Without a change of speed there is nothing between two frames.
    const bool interpolated = values_[interpolation] != 0 && voice.step != one;
    const std::int64_t length = length_ * one;
    // SunVox leaves out the last frame if it has none to go on to.
    const std::int64_t end = interpolated && !repeated ? length - one : length;
    for (std::uint32_t i = 0; i < frames; ++i) {
        if (voice.position >= end) {
            if (!repeated) {
                voice.playing = false;
                return;
            }
            voice.position %= length;
        }
        const float gain = voice.gain.next() / unity_gain;
        const std::int64_t frame = voice.position / one;
        const auto at = [&](std::int64_t place, std::size_t channel) {
            return from_int16(
                values_of_file_[static_cast<std::size_t>(place) * channels_ + channel]);
        };
        const std::int64_t next = frame + 1 == length_ ? 0 : frame + 1;
        const float part = interpolated
                               ? static_cast<float>(voice.position % one) / static_cast<float>(one)
                               : 0.0F;
        for (std::size_t c = 0; c < outputs.size(); ++c) {
            const float value = at(frame, c);
            outputs[c][i] += (value + (at(next, c) - value) * part) * gain;
        }
        voice.position += voice.step;
    }
}

} // namespace tracker::modules
