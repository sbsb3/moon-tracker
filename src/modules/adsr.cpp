// Written from the user manual and the output of SunVox 2.1.4d; see docs/adsr.md.

#include "modules/adsr.h"

#include <algorithm>

namespace tracker::modules {

namespace {

enum NoteAction : std::uint8_t { nothing, first_or_last, always };
enum Mode : std::uint8_t { generator, modulator_mono, modulator_stereo };
enum Smooth : std::uint8_t { no_smoothing, soft_restart, softer_restart, volume_only };
} // namespace

constinit const std::array<ControllerInfo, Adsr::controller_count> Adsr::controller_info{{
    {"volume", "Volume", "", 0, 32768, 32768, Scaling::level, Scope::module, 1},
    {"attack", "Attack", "ms", 0, 10000, 100, Scaling::level, Scope::module, 2},
    {"decay", "Decay", "ms", 0, 10000, 100, Scaling::level, Scope::module, 3},
    {"sustain_level", "Sustain level", "", 0, 32768, 16384, Scaling::level, Scope::module, 4},
    {"release", "Release", "ms", 0, 10000, 100, Scaling::level, Scope::module, 5},
    {"attack_curve", "Attack curve", envelope_curve_names, 0, envelope_curves - 1, 0,
     Scaling::numeric, Scope::module, 6},
    {"decay_curve", "Decay curve", envelope_curve_names, 0, envelope_curves - 1, 0,
     Scaling::numeric, Scope::module, 7},
    {"release_curve", "Release curve", envelope_curve_names, 0, envelope_curves - 1, 0,
     Scaling::numeric, Scope::module, 8},
    {"sustain", "Sustain", "off/on/repeat", 0, 2, EnvelopeSettings::hold, Scaling::numeric,
     Scope::module, 9},
    {"pedal", "Sustain pedal", "off/on", 0, 1, 0, Scaling::numeric, Scope::module, 10},
    {"state", "State", "stop/start", 0, 1, 0, Scaling::numeric, Scope::module, 11},
    {"on_note_on", "On NoteON", "do nothing/start on first note/start", 0, 2, first_or_last,
     Scaling::numeric, Scope::module, 12},
    {"on_note_off", "On NoteOFF", "do nothing/stop on last note/stop", 0, 2, first_or_last,
     Scaling::numeric, Scope::module, 13},
    {"mode", "Mode", "generator/amplitude mod. mono/amplitude mod. stereo", 0, 2, 0,
     Scaling::numeric, Scope::module, 14},
    {"smooth", "Smooth transitions", "off/restart + volume/restart (smoother) + volume/volume", 0,
     3, softer_restart, Scaling::numeric, Scope::module, 15},
}};

void Adsr::prepare(const PrepareInfo& info) {
    sample_rate_ = info.sample_rate;
    share_ = smoothing_share(info.sample_rate);
    held_count_ = 0;
    waiting_off_ = 0;
    waits_for_pedal_ = false;
    started_by_note_ = false;
    envelope_.clear();
    volume_.set(values_[volume]);
    if (values_[state] != 0) {
        start();
    }
}

EnvelopeSettings Adsr::envelope_settings() const noexcept {
    return {.attack_step = envelope_phase_step(sample_rate_, values_[attack]),
            .decay_step = envelope_phase_step(sample_rate_, values_[decay]),
            .release_step = envelope_phase_step(sample_rate_, values_[release]),
            .sustain_level = values_[sustain_level],
            .attack_curve = values_[attack_curve],
            .decay_curve = values_[decay_curve],
            .release_curve = values_[release_curve],
            .sustain = values_[sustain]};
}

unsigned Adsr::process(const ProcessArgs& args) noexcept {
    bool heard = false;
    for_each_segment(
        args, [this](const Event& event) { handle(event); },
        [&](const Segment& segment) {
            settle();
            heard = heard || envelope_.active();
            render(segment);
        });
    return heard ? 2 : 0;
}

void Adsr::handle(const Event& event) noexcept {
    if (event.type != EventType::note_on) {
        settle();
    }
    switch (event.type) {
    case EventType::note_on:
        note_on(event);
        break;
    case EventType::note_off:
        waiting_off_ = event.note;
        break;
    case EventType::all_notes_off:
        held_count_ = 0;
        if (values_[on_note_off] != nothing) {
            stop();
        }
        break;
    case EventType::controller:
        change(event);
        break;
    case EventType::stop:
        held_count_ = 0;
        envelope_.clear();
        waits_for_pedal_ = false;
        if (started_by_note_) {
            values_[state] = 0;
        } else if (values_[state] != 0) {
            start(); // As when the song is loaded, so that it always begins in the same way.
        }
        break;
    default:
        break;
    }
}

void Adsr::change(const Event& event) noexcept {
    const std::int32_t before = event.controller < controller_count ? values_[event.controller] : 0;
    set_controller(event.controller, event.value);
    switch (event.controller) {
    case state:
        if (values_[state] == 0) {
            stop();
        } else if (before == 0 || !envelope_.active()) {
            started_by_note_ = false;
            start();
        }
        break;
    case pedal:
        if (values_[pedal] == 0 && waits_for_pedal_) {
            waits_for_pedal_ = false;
            envelope_.begin_release();
        }
        break;
    default:
        break;
    }
}

void Adsr::settle() noexcept {
    if (waiting_off_ != 0) {
        note_off(std::exchange(waiting_off_, 0));
    }
}

bool Adsr::forget(NoteId note) noexcept {
    const auto held = std::span(held_).first(held_count_);
    const auto found = std::ranges::find(held, note, &Held::note);
    if (found == held.end()) {
        return false;
    }
    *found = held.back();
    --held_count_;
    return true;
}

void Adsr::note_on(const Event& event) noexcept {
    const auto held = std::span(held_).first(held_count_);
    const auto same_lane = std::ranges::find(held, event.lane, &Held::lane);
    if (same_lane != held.end()) {
        // The end of a note that another one replaces doesn't count.
        const NoteId replaced = same_lane->note;
        if (waiting_off_ == replaced) {
            waiting_off_ = 0;
        }
        forget(replaced);
    }
    settle();
    const bool first = held_count_ == 0;
    if (held_count_ < held_.size()) {
        held_[held_count_++] = {event.note, event.lane};
    }
    if (values_[on_note_on] == always || (values_[on_note_on] == first_or_last && first)) {
        started_by_note_ = true;
        start();
    }
}

void Adsr::note_off(NoteId note) noexcept {
    if (forget(note) && (values_[on_note_off] == always ||
                         (values_[on_note_off] == first_or_last && held_count_ == 0))) {
        stop();
    }
}

void Adsr::start() noexcept {
    values_[state] = 1;
    waits_for_pedal_ = false;
    const std::int32_t restart = values_[smooth];
    envelope_.start(envelope_settings(), restart == soft_restart     ? EnvelopeSettings::soft
                                         : restart == softer_restart ? EnvelopeSettings::softer
                                                                     : EnvelopeSettings::hard);
}

void Adsr::stop() noexcept {
    values_[state] = 0;
    if (!envelope_.active()) {
        return;
    }
    if (values_[pedal] != 0) {
        waits_for_pedal_ = true;
    } else {
        envelope_.begin_release();
    }
}

void Adsr::render(const Segment& segment) noexcept {
    std::uint32_t i = 0;
    const bool stereo = values_[mode] == modulator_stereo;
    if (!envelope_.active()) {
        volume_.set(values_[volume]);
    }
    const EnvelopeSettings settings = envelope_settings();
    const bool stopped = values_[state] == 0 && !waits_for_pedal_;
    for (; i < segment.frames && envelope_.active(); ++i) {
        bool repeated = false;
        const float level = envelope_.next(settings, stopped, repeated);
        if (repeated || values_[smooth] == no_smoothing) {
            volume_.set(values_[volume]);
        }
        const float gain =
            level / static_cast<float>(envelope_one) * volume_.next(values_[volume], share_);
        const float left = segment.inputs[0][i];
        const float right = segment.inputs[stereo ? 1 : 0][i];
        segment.outputs[0][i] = values_[mode] == generator ? gain : left * gain;
        segment.outputs[1][i] = values_[mode] == generator ? gain : right * gain;
    }
    for (auto* const output : segment.outputs) {
        std::fill(output + i, output + segment.frames, 0.0F);
    }
}

} // namespace tracker::modules
