// Written from the user manual and the output of SunVox 2.1.4d; see docs/effect-modules.md.

#include "modules/pitch_shifter.h"

#include "modules/frequency.h"

namespace tracker::modules {

namespace {

constexpr std::int32_t no_shift = 600; ///< The stored pitch that changes nothing.
constexpr std::int32_t units_per_note = 10;
constexpr std::int32_t steps_per_note = 64; ///< As steps_per_second() counts.
constexpr std::int32_t c5 = 60;             ///< The note that changes nothing.
constexpr std::int64_t one_frame = 32768;   ///< Unit of the readers' positions.
constexpr std::int32_t full_weight = 32768;
constexpr std::int32_t max_units = 200000; ///< More than any note needs with the smallest scale.
constexpr std::int32_t max_grain = 256;    ///< A quarter of a second.

} // namespace

constinit const std::array<ControllerInfo, PitchShifter::controller_count>
    PitchShifter::controller_info{{
        {"volume", "Volume", "", 0, 512, 256, Scaling::level, Scope::module, 1},
        {.id = "pitch",
         .name = "Pitch",
         .unit = "semitone/10",
         .min = 0,
         .max = 1200,
         .initial = no_shift,
         .sunvox_number = 2,
         .zero = no_shift},
        {"pitch_scale", "Pitch scale", "%", 0, 200, 100, Scaling::level, Scope::module, 3},
        {"feedback", "Feedback", "", 0, 256, 0, Scaling::level, Scope::module, 4},
        {"grain_size", "Grain size", "", 0, max_grain, 64, Scaling::level, Scope::module, 5},
        {"mode", "Mode", "HQ/HQ mono/LQ/LQ mono", 0, 3, 0, Scaling::numeric, Scope::module, 6},
        {"bypass", "Bypass if pitch=0", "off/slow transition/fast transition", 0, 2, 0,
         Scaling::numeric, Scope::module, 7},
    }};

std::uint32_t PitchShifter::half_grain() const noexcept {
    const std::uint64_t size = static_cast<std::uint32_t>(values_[grain_size]);
    const std::uint32_t least = 4 * std::max(info_.sample_rate / 44100, 1U);
    return std::max(static_cast<std::uint32_t>(info_.sample_rate * size / (4 * max_grain) / 2),
                    least);
}

std::int32_t PitchShifter::shift() const noexcept {
    return static_cast<std::int32_t>(std::int64_t{pitch_} * values_[pitch_scale] * steps_per_note /
                                     (units_per_note * 100));
}

void PitchShifter::prepare(const PrepareInfo& info) {
    info_ = info;
    // Room for the largest grain, so that its size can change during playback.
    buffer_.resize(info.sample_rate / 4 + 16);
    static_cast<void>(begin_again());
}

bool PitchShifter::begin_again() noexcept {
    buffer_.clear();
    position_ = 0;
    way_ = 0;
    wet_ = all_wet;
    pitch_ = values_[pitch] - no_shift;
    update(0);
    return true;
}

void PitchShifter::update(std::uint32_t ramp_frames) noexcept {
    volume_.set(values_[volume], ramp_frames);
    feedback_.set(values_[feedback], ramp_frames);
    half_ = half_grain();
    way_ %= half_ * one_frame;
    constexpr std::int32_t base = c5 * steps_per_note;
    const std::int64_t frequency = steps_per_second(base - shift());
    step_ = frequency * one_frame / steps_per_second(base) - one_frame;
}

void PitchShifter::handle(const Event& event) noexcept {
    switch (event.type) {
    case EventType::controller:
        set_controller(event.controller, event.value);
        if (event.controller == pitch) {
            pitch_ = values_[pitch] - no_shift;
        }
        update(info_.smoothing_frames);
        break;
    case EventType::note_on:
    case EventType::pitch: {
        // The scale is taken out again, so that the sound moves by what the note says.
        const std::int64_t up = std::int64_t{pitch_base} - c5 * 256 - event.value;
        const std::int64_t units =
            up * units_per_note * 100 / (std::int64_t{256} * std::max(values_[pitch_scale], 1));
        // A small scale can lead beyond the controller's range.
        pitch_ = static_cast<std::int32_t>(std::clamp<std::int64_t>(units, -max_units, max_units));
        set_controller(pitch, no_shift + pitch_);
        update(info_.smoothing_frames);
        break;
    }
    case EventType::stop:
        buffer_.clear();
        way_ = 0;
        break;
    default:
        break;
    }
}

unsigned PitchShifter::process(const ProcessArgs& args) noexcept {
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [this](const Segment& segment) { render(segment); });
    return 2;
}

void PitchShifter::render(const Segment& segment) noexcept {
    const auto buffer = buffer_.open();
    const std::uint32_t size = buffer_.size();
    const std::int64_t end = half_ * one_frame;
    const std::size_t channels = values_[mode] % 2 != 0 ? 1 : max_channels;
    const bool interpolate = values_[mode] < 2;
    const bool can_bypass = values_[bypass] != 0 && shift() == 0;
    // The fade to the unchanged input lasts a second, or a quarter.
    const std::uint32_t fade = all_wet / info_.sample_rate * (values_[bypass] == 2 ? 4 : 1);
    for (std::uint32_t i = 0; i < segment.frames; ++i) {
        const float level = static_cast<float>(volume_.next()) / 256.0F;
        const bool unchanged = can_bypass && feedback_.off();
        const float back = feedback_.next() / 256.0F;
        const auto whole = static_cast<std::uint32_t>(way_ / one_frame);
        const float part =
            interpolate ? static_cast<float>(way_ % one_frame) / static_cast<float>(one_frame)
                        : 0.0F;
        const float second =
            static_cast<float>(std::uint64_t{whole} * full_weight / half_) / full_weight;
        const float wet_share = static_cast<float>(wet_ >> 15U) / full_weight;
        // Where the readers are. The second one is half a grain behind.
        const std::uint32_t near = (position_ + size - half_ + whole) % size;
        const std::uint32_t far = (near + size - half_) % size;
        for (std::size_t c = 0; c < max_channels; ++c) {
            buffer[c][position_] = segment.inputs[c][i];
        }
        for (std::size_t c = 0; c < channels; ++c) {
            const float* sound = buffer[c];
            const auto read = [&](std::uint32_t at) {
                const float next = sound[at + 1 == size ? 0 : at + 1];
                return sound[at] + (next - sound[at]) * part;
            };
            const float input = segment.inputs[c][i];
            const float wet = read(near) * (1.0F - second) + read(far) * second;
            buffer[c][position_] = without_denormals(input + wet * back);
            segment.outputs[c][i] = input * (1.0F - wet_share) + wet * wet_share * level;
        }
        position_ = position_ + 1 == size ? 0 : position_ + 1;
        way_ += step_;
        if (way_ < 0 || way_ >= end) {
            way_ %= end;
            way_ += way_ < 0 ? end : 0;
        }
        wet_ = unchanged ? wet_ - std::min(wet_, fade) : std::min(wet_ + fade, all_wet);
    }
    if (channels == 1) {
        std::copy_n(segment.outputs[0], segment.frames, segment.outputs[1]);
    }
}

} // namespace tracker::modules
