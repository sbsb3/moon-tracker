#include "engine/sound_recorder.h"

namespace tracker::engine {

std::uint32_t SoundRecorder::begin(std::uint32_t module,
                                   const modules::SoundFormat& format) noexcept {
    if (++last_take_ == 0) {
        ++last_take_;
    }
    // If there is no room, the control thread doesn't know this take, and ignores the rest of it.
    static_cast<void>(pieces_.push(
        {.type = Piece::Type::begin, .take = last_take_, .module = module, .format = format}));
    return last_take_;
}

void SoundRecorder::add(std::uint32_t take, const float* left, const float* right,
                        std::uint32_t frames, std::uint32_t stride) noexcept {
    if (frames == 0) {
        return;
    }
    const std::uint32_t values = right != nullptr ? 2 * frames : frames;
    const std::size_t used = written_ - fetched_.load(std::memory_order_acquire);
    if (values > capacity - used || pieces_.size() >= max_pieces - reserved_pieces) {
        lost_.fetch_add(frames, std::memory_order_relaxed);
        return;
    }
    std::size_t place = written_;
    for (std::uint32_t i = 0; i < frames; ++i) {
        const std::size_t frame = std::size_t{i} * stride;
        sound_[place++ % capacity] = left[frame];
        if (right != nullptr) {
            sound_[place++ % capacity] = right[frame];
        }
    }
    written_ = place;
    // Only this thread adds pieces, so there still is room.
    static_cast<void>(pieces_.push({.type = Piece::Type::sound, .take = take, .values = values}));
}

void SoundRecorder::end(std::uint32_t take) noexcept {
    static_cast<void>(pieces_.push({.type = Piece::Type::end, .take = take}));
}

bool SoundRecorder::pop(Piece& piece, std::vector<float>& sound) {
    sound.clear();
    if (!pieces_.pop(piece)) {
        return false;
    }
    const auto start = fetched_.load(std::memory_order_relaxed);
    sound.reserve(piece.values);
    for (std::size_t i = 0; i < piece.values; ++i) {
        sound.push_back(sound_[(start + i) % capacity]);
    }
    fetched_.store(start + piece.values, std::memory_order_release);
    return true;
}

} // namespace tracker::engine
