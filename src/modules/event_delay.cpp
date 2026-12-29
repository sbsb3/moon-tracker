// Written from the output of SunVox 2.1.4d; see docs/event-modules.md.

#include "modules/event_delay.h"

#include "modules/event_tools.h"

#include <algorithm>

namespace tracker::modules {

namespace {

constexpr std::size_t queue_size = 1024;
constexpr std::int32_t full_feedback = 32768;
/// The lowest bits of a note's ID count its repetitions.
constexpr unsigned repeat_bits = 16;
constexpr NoteId repeat_mask = (NoteId{1} << repeat_bits) - 1;

constexpr NoteId next_repeat(NoteId note) noexcept {
    return (note & ~repeat_mask) | ((note + 1) & repeat_mask);
}

} // namespace

bool EventDelay::NoteSet::remove(NoteId note) noexcept {
    const auto notes = std::span(notes_).first(count_);
    const auto found = std::ranges::find(notes, note);
    if (found == notes.end()) {
        return false;
    }
    *found = notes.back();
    --count_;
    return true;
}

void EventDelay::prepare() {
    queue_.assign(queue_size, {});
    now_ = 0;
    forget();
}

void EventDelay::forget() noexcept {
    first_ = 0;
    count_ = 0;
    open_.clear();
    sounding_.clear();
}

void EventDelay::receive(const Event& event, EventOutput& output) noexcept {
    switch (event.type) {
    case EventType::note_on:
    case EventType::note_off:
    case EventType::pitch:
    case EventType::velocity:
    case EventType::sample_offset:
    case EventType::relative_offset: {
        auto delayed = event;
        delayed.note = event.note << repeat_bits;
        push(delayed, now_);
        break;
    }
    case EventType::all_notes_off:
    case EventType::stop:
        for (const auto note : sounding_.all()) {
            output.send(EventOutput::all_ports, note_off_event(note, event.offset));
        }
        forget();
        break;
    default:
        break;
    }
}

void EventDelay::push(const Event& event, std::uint64_t time) noexcept {
    // Every open note has a place reserved for its end.
    const std::size_t room = queue_.size() - count_ - open_.size();
    if (event.type == EventType::note_on) {
        if (room < 2 || open_.full()) {
            return;
        }
        open_.add(event.note);
    } else if (event.type == EventType::note_off) {
        if (!open_.remove(event.note)) {
            return;
        }
    } else if (room < 1) {
        return;
    }
    queue_[(first_ + count_) % queue_.size()] = {event, time};
    ++count_;
}

void EventDelay::send(Event event, const Settings& settings, std::uint32_t offset,
                      EventOutput& output) noexcept {
    event.offset = offset;
    if (event.type == EventType::note_on || event.type == EventType::velocity) {
        event.velocity =
            std::min(event.velocity * settings.wet / max_velocity * settings.volume / max_velocity,
                     max_velocity);
    }
    if (event.type == EventType::note_on) {
        if (sounding_.full()) {
            return;
        }
        sounding_.add(event.note);
    } else if (event.type == EventType::note_off && !sounding_.remove(event.note)) {
        return;
    }
    output.send(EventOutput::all_ports, event);
}

void EventDelay::advance(const Segment& segment, const Settings& settings,
                         EventOutput& output) noexcept {
    const std::uint64_t end = now_ + segment.frames;
    const bool repeats = settings.feedback > 0 && settings.frames >= min_repeat_frames;
    while (count_ > 0 && queue_[first_].time + settings.frames < end) {
        const auto item = queue_[first_];
        first_ = (first_ + 1) % queue_.size();
        --count_;
        // Late if the delay has just become shorter.
        const std::uint64_t due = std::max(item.time + settings.frames, now_);
        send(item.event, settings, segment.offset + static_cast<std::uint32_t>(due - now_), output);
        if (repeats) {
            auto next = item.event;
            next.note = next_repeat(next.note);
            next.velocity = static_cast<std::int32_t>(std::int64_t{next.velocity} *
                                                      settings.feedback / full_feedback);
            if (next.type != EventType::note_on || next.velocity > 0) {
                push(next, due);
            }
        }
    }
    now_ = end;
}

} // namespace tracker::modules
