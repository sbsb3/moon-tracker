#pragma once

#include "modules/module.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

/// What the built-in modules have in common.
namespace tracker::modules {

/// Holds the controller values. `Derived` has a `static_descriptor` and an array
/// `controller_info` with `Count` entries.
template <typename Derived, std::size_t Count> class BasicModule : public Module {
public:
    [[nodiscard]] const Descriptor& descriptor() const noexcept final {
        return Derived::static_descriptor;
    }
    [[nodiscard]] std::span<const ControllerInfo> controllers() const noexcept final {
        return Derived::controller_info;
    }
    [[nodiscard]] std::int32_t controller(std::size_t index) const noexcept final {
        return index < Count ? values_[index] : 0;
    }
    void set_controller(std::size_t index, std::int32_t value) noexcept final {
        if (index < Count) {
            const auto& info = Derived::controller_info[index];
            values_[index] = std::clamp(value, info.min, info.limit());
        }
    }

protected:
    /// Follows a change of a controller, whose value can depend on the unit that is set now.
    void take_change(const Event& event) noexcept {
        auto value = event.value;
        if (event.controller < Count && event.automation >= 0) {
            const ControllerInfo& info = Derived::controller_info[event.controller];
            if (!info.unit_maxima.empty()) {
                value = info.in_unit([this](std::size_t index) { return values_[index]; })
                            .from_automation(event.automation);
            }
        }
        set_controller(event.controller, value);
    }

    BasicModule() {
        static_assert(std::tuple_size_v<std::remove_cvref_t<decltype(Derived::controller_info)>> ==
                      Count);
        for (std::size_t i = 0; i < Count; ++i) {
            values_[i] = Derived::controller_info[i].initial;
        }
    }

    std::array<std::int32_t, Count> values_{};
};

/// An option for something that SunVox does in old songs. It has no such data, so the block is
/// ours.
[[nodiscard]] constexpr ControllerInfo old_behaviour(std::uint16_t block, std::string_view id,
                                                     std::string_view name, std::uint8_t bit) {
    return {.id = id,
            .name = name,
            .unit = "off/on",
            .max = 1,
            .scaling = Scaling::numeric,
            .option = {.block = block, .byte = 0, .bit = bit, .count = 1}};
}

/// The bytes of a data block, or nothing. The last block with a number counts.
[[nodiscard]] inline std::span<const std::byte> find_data(std::span<const DataBlock> blocks,
                                                          std::uint32_t index) noexcept {
    for (std::size_t i = blocks.size(); i > 0; --i) {
        if (blocks[i - 1].index == index) {
            return blocks[i - 1].bytes;
        }
    }
    return {};
}

/// Little-endian numbers in a data block. Bytes after its end count as zero.
[[nodiscard]] constexpr std::int32_t read_u8(std::span<const std::byte> bytes,
                                             std::size_t offset) noexcept {
    return offset < bytes.size() ? std::to_integer<std::int32_t>(bytes[offset]) : 0;
}
[[nodiscard]] constexpr std::int32_t read_i8(std::span<const std::byte> bytes,
                                             std::size_t offset) noexcept {
    return static_cast<std::int8_t>(read_u8(bytes, offset));
}
[[nodiscard]] constexpr std::int32_t read_u16(std::span<const std::byte> bytes,
                                              std::size_t offset) noexcept {
    return read_u8(bytes, offset) | read_u8(bytes, offset + 1) << 8;
}
[[nodiscard]] constexpr std::uint32_t read_u32(std::span<const std::byte> bytes,
                                               std::size_t offset) noexcept {
    return static_cast<std::uint32_t>(read_u16(bytes, offset)) |
           static_cast<std::uint32_t>(read_u16(bytes, offset + 2)) << 16U;
}

/// Part of a block without events inside.
struct Segment {
    std::uint32_t offset = 0; ///< In the block.
    std::uint32_t frames = 0;
    std::array<const float*, max_channels> inputs{};
    std::array<float*, max_channels> outputs{};
};

/// Splits a block at its events. Calls `handle(event)` and `render(segment)` in order.
template <typename Handle, typename Render>
void for_each_segment(const ProcessArgs& args, Handle handle, Render render) {
    std::uint32_t done = 0;
    auto event = args.events.begin();
    while (true) {
        for (; event != args.events.end() && event->offset <= done; ++event) {
            handle(*event);
        }
        if (done == args.frames) {
            return;
        }
        const std::uint32_t end =
            event == args.events.end() ? args.frames : std::min(event->offset, args.frames);
        Segment segment;
        segment.offset = done;
        segment.frames = end - done;
        for (std::size_t c = 0; c < max_channels; ++c) {
            segment.inputs[c] = args.inputs[c] == nullptr ? nullptr : args.inputs[c] + done;
            segment.outputs[c] = args.outputs[c] + done;
        }
        render(std::as_const(segment));
        done = end;
    }
}

/// The voices of a synth. `Voice` has the members `note` and `playing`.
template <typename Voice, std::size_t Size> class VoicePool {
public:
    /// The next free voice among the first `count`, or simply the next one if all are busy.
    [[nodiscard]] Voice& next(std::size_t count) noexcept {
        const auto advance = [&] { next_ = next_ + 1 >= count ? 0 : next_ + 1; };
        std::size_t tried = 0;
        while (tried < count && voices_[next_].playing) {
            advance();
            ++tried;
        }
        if (tried == count) {
            advance();
        }
        return voices_[next_];
    }

    /// The same, but if there are fewer voices than before and the next one isn't among them, the
    /// search begins anew. The other two then return a voice that isn't heard, as the original.
    [[nodiscard]] Voice& next_within(std::size_t count) noexcept {
        if (next_ < count) {
            return next(count);
        }
        next_ = 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (!voices_[i].playing) {
                next_ = i;
                break;
            }
        }
        return voices_[next_];
    }

    /// As next(), but if all are busy, the next one that has been released comes first, as in
    /// newer versions of SunVox. `Voice` also has the member `held`.
    [[nodiscard]] Voice& next_released(std::size_t count) noexcept {
        auto& voice = next(count);
        if (voice.playing && voice.held) {
            for (std::size_t i = 1; i < count; ++i) {
                const std::size_t place = (next_ + i) % count;
                if (!voices_[place].held) {
                    next_ = place;
                    break;
                }
            }
        }
        return voices_[next_];
    }

    /// The voice that plays a note, or null.
    [[nodiscard]] Voice* find(NoteId note) noexcept {
        if (note != 0) {
            for (auto& voice : voices_) {
                if (voice.note == note) {
                    return &voice;
                }
            }
        }
        return nullptr;
    }

    void reset() noexcept {
        voices_ = {};
        next_ = 0;
    }

    [[nodiscard]] std::span<Voice> all() noexcept { return voices_; }
    [[nodiscard]] std::span<Voice> first(std::int32_t count) noexcept {
        return std::span(voices_).first(static_cast<std::size_t>(count));
    }

private:
    std::array<Voice, Size> voices_{};
    std::size_t next_ = 0;
};

/// Divides time into the steps of a module that works at a rate of its own. A step that is due
/// between two blocks belongs to the end of the first one.
class StepClock {
public:
    /// A faster clock would only cost time, and fill the queue of events.
    static constexpr std::uint32_t min_step_frames = 16;

    void reset(std::uint32_t sample_rate) noexcept {
        sample_rate_ = sample_rate;
        position_ = 0;
    }
    void set_rate(std::int32_t hertz) noexcept {
        rate_ = std::clamp(static_cast<std::uint32_t>(std::max(hertz, 1)), 1U,
                           sample_rate_ / min_step_frames);
    }
    /// Frames until the next step is due, at least one.
    [[nodiscard]] std::uint32_t frames_left() const noexcept {
        return (sample_rate_ - position_ + rate_ - 1) / rate_;
    }
    /// Moves on by at most frames_left(). True if a step is due then.
    bool advance(std::uint32_t frames) noexcept {
        position_ += frames * rate_;
        if (position_ < sample_rate_) {
            return false;
        }
        position_ -= sample_rate_;
        return true;
    }

private:
    std::uint32_t sample_rate_ = 44100;
    std::uint32_t rate_ = 1;     ///< Steps per second.
    std::uint32_t position_ = 0; ///< Below sample_rate_: frames since the last step, times rate_.
};

/// Sound memory of an effect.
class StereoBuffer {
public:
    /// Allocates and clears. At least one frame.
    void resize(std::uint32_t frames) {
        for (auto& channel : channels_) {
            channel.assign(std::max(frames, 1U), 0.0F);
        }
        used_ = false;
    }
    /// Costs nothing if nothing was written since the last time.
    void clear() noexcept {
        if (std::exchange(used_, false)) {
            for (auto& channel : channels_) {
                std::fill(channel.begin(), channel.end(), 0.0F);
            }
        }
    }
    [[nodiscard]] std::uint32_t size() const noexcept {
        return static_cast<std::uint32_t>(channels_[0].size());
    }
    /// For reading and writing.
    [[nodiscard]] std::array<float*, max_channels> open() noexcept {
        used_ = true;
        return {channels_[0].data(), channels_[1].data()};
    }

private:
    std::array<std::vector<float>, max_channels> channels_;
    bool used_ = false;
};

} // namespace tracker::modules
