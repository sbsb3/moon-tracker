// Written from the description in the SunVox manual, and from what SunVox 2.1.4d does when it is
// used as a black box. docs/event-modules.md has the details and the guesses.

#include "modules/glide.h"

#include "modules/event_tools.h"

#include <cmath>

namespace tracker::modules {

namespace {

constexpr std::int32_t immediate = 1000;

} // namespace

constinit const std::array<ControllerInfo, Glide::controller_count> Glide::controller_info{{
    {"response", "Response", "", 0, 1000, 500, Scaling::level, Scope::module, 1},
    {"sample_rate", "Sample rate", "Hz", 1, 32768, 150, Scaling::level, Scope::module, 2},
    {"reset_on_first", "Reset on 1st note", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 3},
    {"polyphony", "Polyphony", "off/on", 0, 1, 1, Scaling::numeric, Scope::module, 4},
    {"pitch", "Pitch", "/ 10 semitones", 0, 1200, 600, Scaling::level, Scope::module, 5, false,
     600},
    {"pitch_scale", "Pitch scale", "percent", 0, 200, 100, Scaling::level, Scope::module, 6},
    {"reset", "Reset", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 7},
    {"octave", "Octave", "", 0, 20, 10, Scaling::numeric, Scope::module, 8, false, 10},
    {"multiply", "Frequency multiply", "", 1, 256, 1, Scaling::numeric, Scope::module, 9},
    {"divide", "Frequency divide", "", 1, 256, 1, Scaling::numeric, Scope::module, 10},
}};

void Glide::prepare(const PrepareInfo& info) {
    sample_rate_ = info.sample_rate;
    lines_ = {};
    held_.clear();
    clock_.reset(sample_rate_);
    clock_.set_rate(values_[rate]);
}

unsigned Glide::process(const ProcessArgs& args) noexcept {
    if (args.event_output == nullptr) {
        return 0;
    }
    for_each_segment(
        args, [&](const Event& event) { handle(event, *args.event_output); },
        [&](const Segment& segment) {
            for (std::uint32_t done = 0; done < segment.frames;) {
                const auto frames = std::min(clock_.frames_left(), segment.frames - done);
                done += frames;
                if (clock_.advance(frames)) {
                    step(segment.offset + done, *args.event_output);
                }
            }
        });
    return 0;
}

void Glide::handle(const Event& event, EventOutput& output) noexcept {
    const bool mono = values_[polyphony] == 0;
    switch (event.type) {
    case EventType::note_on:
        if (mono) {
            start_mono(event, output);
        } else {
            start(event, output);
        }
        break;
    case EventType::note_off:
        if (mono) {
            auto& line = lines_.front();
            const bool latest = held_.is_latest(event.note);
            held_.remove(event.note);
            if (const auto* before = held_.latest(); latest && before != nullptr) {
                line.input = before->value;
                line.target = moved(line.input);
            } else if (latest) {
                release_all(event.offset, output);
            }
        } else if (auto* line = find(event.note); line != nullptr && line->held) {
            line->held = false;
            output.send(EventOutput::all_ports, event);
        }
        break;
    case EventType::pitch:
        // The clock's next step moves the line, also if the response is immediate.
        if (mono) {
            if (held_.change(event.note, note_of(event.value))) {
                lines_.front().input = note_of(event.value);
                lines_.front().target = moved(lines_.front().input);
            }
        } else if (auto* line = find(event.note)) {
            line->input = note_of(event.value);
            line->target = moved(line->input);
        }
        break;
    case EventType::velocity:
    case EventType::sample_offset:
    case EventType::relative_offset:
        if (mono ? held_.is_latest(event.note) : find(event.note) != nullptr) {
            auto passed = event;
            passed.note = mono ? lines_.front().note : event.note;
            output.send(EventOutput::all_ports, passed);
        }
        break;
    case EventType::controller: {
        const auto before = values_[polyphony];
        set_controller(event.controller, event.value);
        if (event.controller == reset_notes) {
            if (values_[reset_notes] != 0) {
                release_all(event.offset, output);
                lines_ = {};
                values_[reset_notes] = 0;
            }
        } else if (event.controller == rate) {
            clock_.set_rate(values_[rate]);
        } else if (event.controller == polyphony) {
            if (values_[polyphony] != before) {
                release_all(event.offset, output);
            }
        } else {
            for (auto& line : lines_) {
                line.target = moved(line.input);
            }
        }
        break;
    }
    case EventType::all_notes_off:
        release_all(event.offset, output);
        break;
    case EventType::stop:
        release_all(event.offset, output);
        lines_ = {};
        clock_.reset(sample_rate_);
        break;
    default:
        break;
    }
}

void Glide::start(const Event& event, EventOutput& output) noexcept {
    const bool active = std::ranges::any_of(lines_, &Line::held);
    auto& line = line_for(event.lane);
    if (line.held) {
        output.send(EventOutput::all_ports, note_off_event(line.note, event.offset));
    }
    begin(line, event, active || values_[reset_on_first] == 0, output);
}

void Glide::start_mono(const Event& event, EventOutput& output) noexcept {
    auto& line = lines_.front();
    held_.add(event.note, note_of(event.value));
    if (line.held) {
        line.input = note_of(event.value);
        line.target = moved(line.input);
        return;
    }
    begin(line, event, values_[reset_on_first] == 0, output);
}

void Glide::begin(Line& line, const Event& event, bool slides, EventOutput& output) noexcept {
    // Before the first note, there is nothing to slide from.
    const auto& last = lines_[last_line_];
    slides = slides && last.note != 0 && values_[response] != immediate;
    const double from = last.current;
    line.note = event.note;
    line.age = ++last_age_;
    line.input = note_of(event.value);
    line.target = moved(line.input);
    line.current = slides ? from : line.target;
    line.sent = static_cast<std::int32_t>(std::lround(line.current));
    line.held = true;
    last_line_ = static_cast<std::size_t>(&line - lines_.data());
    output.send(EventOutput::all_ports,
                note_on_event(line.note, line.sent, event.velocity, event.lane, event.offset));
}

void Glide::release_all(std::uint32_t offset, EventOutput& output) noexcept {
    held_.clear();
    for (auto& line : lines_) {
        if (line.held) {
            line.held = false;
            output.send(EventOutput::all_ports, note_off_event(line.note, offset));
        }
    }
}

void Glide::step(std::uint32_t offset, EventOutput& output) noexcept {
    for (auto& line : lines_) {
        const double distance = line.target - line.current;
        if (line.note == 0 || distance == 0.0) {
            continue;
        }
        if (std::fabs(distance) < 1.0) {
            line.current = line.target;
        } else {
            line.current += distance * std::max(values_[response], 1) / immediate;
        }
        send_pitch(line, offset, output);
    }
}

void Glide::send_pitch(Line& line, std::uint32_t offset, EventOutput& output) noexcept {
    const auto note = static_cast<std::int32_t>(std::lround(line.current));
    if (note != line.sent) {
        line.sent = note;
        output.send(EventOutput::all_ports, pitch_event(line.note, note, offset));
    }
}

Glide::Line* Glide::find(NoteId note) noexcept {
    const auto line = std::ranges::find(lines_, note, &Line::note);
    return note == 0 || line == lines_.end() ? nullptr : &*line;
}

Glide::Line& Glide::line_for(std::uint64_t lane) noexcept {
    // The line itself, or else an unused one, the oldest that is silent, or the oldest.
    const auto rank = [lane](const Line& line) {
        const int kind = line.note != 0 && line.lane == lane ? 0
                         : line.note == 0                    ? 1
                         : !line.held                        ? 2
                                                             : 3;
        return std::pair(kind, line.age);
    };
    auto& line = *std::ranges::min_element(lines_, {}, rank);
    line.lane = lane; // A line that is taken over slides on from its last note.
    return line;
}

std::int32_t Glide::moved(std::int32_t note) const noexcept {
    note += (values_[pitch] - controller_info[pitch].zero) * semitone * values_[pitch_scale] / 1000;
    note += (values_[octaves] - controller_info[octaves].zero) * octave;
    if (values_[multiply] != values_[divide]) {
        note += static_cast<std::int32_t>(std::lround(
            octave * std::log2(static_cast<double>(values_[multiply]) / values_[divide])));
    }
    return note;
}

} // namespace tracker::modules
