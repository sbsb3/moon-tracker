#include "engine/midi_sender.h"

#include <algorithm>
#include <cstdlib>

namespace tracker::engine {

namespace {

constexpr std::int64_t nanoseconds_per_second = 1'000'000'000;
/// How far a block can be from where it is expected before the time starts anew.
constexpr std::int64_t max_deviation = nanoseconds_per_second / 20;
/// Share of the deviation that each block makes up for.
constexpr std::int64_t correction = 32;

std::int64_t duration(std::uint32_t frames, std::uint32_t sample_rate) noexcept {
    return std::int64_t{frames} * nanoseconds_per_second / std::max(sample_rate, 1U);
}

} // namespace

std::uint64_t midi_port_id(std::string_view name) noexcept {
    if (name.empty()) {
        return 0;
    }
    std::uint64_t id = 14695981039346656037U; // FNV-1a.
    for (const char c : name) {
        id = (id ^ static_cast<unsigned char>(c)) * 1099511628211U;
    }
    return id == 0 ? 1 : id;
}

void MidiSender::begin_block(std::int64_t time, std::uint32_t frames,
                             std::uint32_t sample_rate) noexcept {
    sample_rate_ = sample_rate;
    const auto length = duration(frames, sample_rate);
    const auto deviation = time - next_block_time_;
    if (std::abs(deviation) > std::max(max_deviation, 2 * length)) {
        block_time_ = time;
    } else {
        // Never before the last block, so that messages keep their order.
        block_time_ = std::max(next_block_time_ + deviation / correction, block_time_);
    }
    next_block_time_ = block_time_ + length;
}

bool MidiSender::add(std::uint64_t port, std::initializer_list<std::uint8_t> bytes,
                     std::uint32_t offset, bool ends_note) noexcept {
    OutgoingMidi outgoing{.port = port, .message = {}};
    if (bytes.size() > outgoing.message.bytes.size() ||
        (!ends_note && queue_.size() >= capacity - capacity / 4)) {
        return false;
    }
    std::ranges::copy(bytes, outgoing.message.bytes.begin());
    outgoing.message.size = static_cast<std::uint8_t>(bytes.size());
    outgoing.message.time = block_time_ + duration(offset, sample_rate_);
    return queue_.push(outgoing);
}

} // namespace tracker::engine
