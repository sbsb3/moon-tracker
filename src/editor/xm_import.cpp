#include "editor/xm_import.h"

#include "core/edit.h"
#include "editor/instrument.h"
#include "editor/module_types.h"
#include "modules/module.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace tracker::editor {

namespace {

using core::NoteEvent;
using formats::IssueKind;
using formats::XmCell;

/// Limits on hostile files.
constexpr std::size_t max_lines = 65536;
constexpr std::size_t max_events = std::size_t{1} << 21U;
constexpr std::size_t max_cells = std::size_t{1} << 22U;
constexpr std::uint32_t max_pattern_lines = 256;

constexpr std::int32_t full_volume = 64;
constexpr std::int32_t middle_panning = 128;
constexpr double middle_period = 428; ///< Of an Amiga, for middle_pitch.
constexpr double middle_pitch = 48;   ///< In semitones above the lowest note.
constexpr double highest_pitch = 119;

/// Effects of the files.
enum XmEffect : std::uint8_t {
    xm_arpeggio = 0x0,
    xm_slide_up = 0x1,
    xm_slide_down = 0x2,
    xm_slide_to_note = 0x3,
    xm_vibrato = 0x4,
    xm_slide_to_note_and_volume = 0x5,
    xm_vibrato_and_volume = 0x6,
    xm_tremolo = 0x7,
    xm_panning = 0x8,
    xm_offset = 0x9,
    xm_volume_slide = 0xA,
    xm_jump = 0xB,
    xm_volume = 0xC,
    xm_break = 0xD,
    xm_extended = 0xE,
    xm_tempo = 0xF,
    xm_global_volume = 0x10,
    xm_global_volume_slide = 0x11,
    xm_key_off = 0x14,
    xm_envelope_position = 0x15,
    xm_panning_slide = 0x19,
    xm_retrigger = 0x1B,
    xm_tremor = 0x1D,
    xm_extra_fine_slide = 0x21,
};

/// The first digit of the parameter of xm_extended.
enum XmExtended : std::uint8_t {
    xm_fine_slide_up = 0x1,
    xm_fine_slide_down = 0x2,
    xm_glissando = 0x3,
    xm_vibrato_shape = 0x4,
    xm_finetune = 0x5,
    xm_loop = 0x6,
    xm_tremolo_shape = 0x7,
    xm_coarse_panning = 0x8,
    xm_retrigger_note = 0x9,
    xm_fine_volume_up = 0xA,
    xm_fine_volume_down = 0xB,
    xm_cut = 0xC,
    xm_delay = 0xD,
    xm_repeat_row = 0xE,
};

/// Ours, from docs/pattern-effects.md.
enum Effect : std::uint8_t {
    slide_up = 0x01,
    slide_down = 0x02,
    slide_to_note = 0x03,
    vibrato = 0x04,
    bend_up = 0x05,
    bend_down = 0x06,
    arpeggio = 0x08,
    sample_offset = 0x09,
    volume_slide = 0x0A,
    speed = 0x0F,
    retrigger = 0x19,
    cut = 0x1C,
    delay = 0x1D,
    set_bpm = 0x1F,
    set_options = 0x34,
    line_delay = 0x40,
};
constexpr std::uint16_t cut_volume = 0x1000;
constexpr std::uint16_t no_volume_slide_on_first_tick = 0x0200;
constexpr std::uint8_t panning_controller = 2; ///< Of the Sampler.
constexpr std::uint8_t volume_controller = 1;  ///< Of the Amplifier.
constexpr std::int32_t amplifier_unit = 128;   ///< 64 of them are its normal volume.

std::int32_t high_digit(std::int32_t value) { return value >> 4; }
std::int32_t low_digit(std::int32_t value) { return value & 0x0F; }

/// Upwards is positive. Only one of the digits counts.
std::int32_t slide_of(std::int32_t parameter) {
    return high_digit(parameter) != 0 ? high_digit(parameter) : -low_digit(parameter);
}

std::uint8_t velocity_of(std::int32_t volume) { return static_cast<std::uint8_t>(volume * 2 + 1); }

/// An event before the tracks are laid out: channels get as many as they need in the whole song.
struct Placed {
    std::uint16_t line = 0;
    std::uint16_t channel = 0;
    std::uint8_t voice = 0; ///< Each channel has two; see Importer::end_old_note().
    std::uint8_t depth = 0; ///< Further effects of the same cell come one track after another.
    NoteEvent event;

    bool operator==(const Placed&) const = default;
};

/// A part of the song that becomes a pattern, or a clone if the same was there before.
struct Segment {
    std::size_t source = 0; ///< Pattern in the file.
    std::size_t start = 0;
    std::uint32_t lines = 0;
    std::vector<Placed> events;
};

/// What an effect of a channel does without a parameter.
struct Memory {
    std::int32_t up = 0;
    std::int32_t down = 0;
    std::int32_t to_note = 0;
    std::int32_t fine_up = 0;
    std::int32_t fine_down = 0;
    std::int32_t extra_fine_up = 0;
    std::int32_t extra_fine_down = 0;
    std::int32_t vibrato_speed = 0;
    std::int32_t vibrato_depth = 0;
    std::int32_t volume = 0;
    std::int32_t fine_volume_up = 0;
    std::int32_t fine_volume_down = 0;
    std::int32_t global_volume = 0;
    std::int32_t panning = 0;
    std::int32_t offset = 0;
    std::int32_t retrigger = 0;
};

struct Channel {
    std::optional<std::size_t> instrument; ///< The last one named.
    const formats::XiSample* sample = nullptr;
    std::size_t module = 0; ///< Of the note that sounds, or 0.
    bool rings = false;     ///< The note would go on after its end, because of its envelope.
    bool released = false;
    std::uint8_t voice = 0;
    double tuning = 0;      ///< Of the sample, in semitones.
    double pitch = 0;       ///< In semitones above the lowest note, without the tuning.
    double target = 0;      ///< Of a slide to a note.
    bool displaced = false; ///< A vibrato has left the pitch somewhere else.
    std::int32_t volume = 0;
    std::int32_t sent_volume = 0; ///< What our engine has.
    std::int32_t panning = middle_panning;
    std::int32_t sent_panning = 0;
    std::uint32_t loop_row = 0;
    std::int32_t loops_left = 0;
    Memory memory;
};

/// The events for one cell of the file.
class CellBuilder {
public:
    NoteEvent main;

    void add_effect(std::uint8_t effect, std::int32_t value) {
        auto& event = main.effect == 0 && main.controller == 0 ? main : add();
        event.effect = effect;
        event.value = static_cast<std::uint16_t>(value);
    }
    void add_controller(std::uint8_t controller, std::int32_t value) {
        // Effects that delay a cell by parts of the line leave the value to the controller.
        const bool free = main.effect == 0 || main.effect >= line_delay;
        auto& event = free && main.controller == 0 ? main : add();
        event.controller = controller;
        event.value = static_cast<std::uint16_t>(value);
    }
    [[nodiscard]] const std::vector<NoteEvent>& more() const { return more_; }

private:
    NoteEvent& add() {
        auto& event = more_.emplace_back();
        event.note = NoteEvent::previous_track;
        return event;
    }

    std::vector<NoteEvent> more_;
};

class Importer {
public:
    explicit Importer(const formats::XmSong& file) : file_(file) {}

    formats::ImportResult<core::Project> run() {
        if (file_.orders.empty()) {
            return {std::nullopt, "the song is empty", {}};
        }
        song_ = make_project();
        song_.patterns.clear();
        song_.modules.resize(1);
        song_.modules[0]->inputs.clear();
        song_.modules[0]->input_ports.clear();
        song_.name = file_.name;
        speed_ = std::clamp<std::int32_t>(static_cast<std::int32_t>(file_.speed & 0xFFFFU), 1, 31);
        bpm_ = std::clamp<std::int32_t>(static_cast<std::int32_t>(file_.bpm & 0xFFFFU), 32, 255);
        song_.ticks_per_line = speed_;
        song_.bpm = bpm_;
        add_modules();
        channels_.resize(file_.channels);
        for (std::size_t c = 0; c < channels_.size(); ++c) {
            // The channels of an Amiga go to the left, right, right and left. Half as far, because
            // few people want that much with headphones.
            const bool left = c % 4 == 0 || c % 4 == 3;
            channels_[c].panning = !file_.from_mod ? middle_panning : left ? 64 : 192;
        }
        play();
        add_patterns();
        core::set_supertracks(song_, true); // So that notes sound on from pattern to pattern.
        return {std::move(song_), {}, issues_.take()};
    }

private:
    // Modules.

    void add_modules() {
        const auto* const sampler = find_module_type(sampler_type);
        const auto is_heard = [](const formats::XiInstrument& instrument) {
            return std::ranges::any_of(instrument.samples,
                                       [](const auto& sample) { return !sample.values.empty(); });
        };
        module_of_.resize(file_.instruments.size());
        const auto count =
            static_cast<std::size_t>(std::ranges::count_if(file_.instruments, is_heard));
        std::size_t place = 0;
        for (std::size_t i = 0; i < file_.instruments.size(); ++i) {
            if (!is_heard(file_.instruments[i])) {
                continue; // Often a line of a text.
            }
            auto instrument = file_.instruments[i];
            // The files count sine, square and two ramps, of which we have one.
            constexpr std::array<std::uint8_t, 4> shapes{0, 2, 1, 1};
            instrument.vibrato_type = shapes[instrument.vibrato_type & 3U];
            auto module = make_module(*sampler);
            module.name =
                instrument.name.empty() ? std::format("Instrument {}", i + 1) : instrument.name;
            write_instrument(module, instrument);
            const auto polyphony =
                std::ranges::find(sampler->controllers, "polyphony", &modules::ControllerInfo::id);
            // Old notes fade out silently for a while.
            set_controller(module, *sampler, *polyphony,
                           std::clamp(static_cast<std::int32_t>(file_.channels) * 2, 8, 32));
            constexpr std::size_t column = 8;
            const auto in_column =
                static_cast<std::int32_t>(std::min(column, count - place / column * column));
            module.x = song_.modules[0]->x - 320 - static_cast<std::int32_t>(place / column) * 160;
            module.y = song_.modules[0]->y - (in_column - 1) * 48 +
                       static_cast<std::int32_t>(place % column) * 96;
            ++place;
            module_of_[i] = core::add_module(song_, std::move(module)).value_or(0);
        }
        std::size_t target = 0;
        if (std::ranges::any_of(file_.patterns, [](const formats::XmPattern& pattern) {
                return std::ranges::any_of(pattern.cells, [](const XmCell& cell) {
                    return cell.effect == xm_global_volume || cell.effect == xm_global_volume_slide;
                });
            })) {
            auto amplifier = make_module(*find_module_type("Amplifier"));
            amplifier.name = "Global volume";
            amplifier.x = song_.modules[0]->x - 160;
            amplifier.y = song_.modules[0]->y;
            amplifier_ = core::add_module(song_, std::move(amplifier)).value_or(0);
            target = amplifier_;
            if (target != 0) {
                core::connect(song_, target, 0);
            }
        }
        for (const auto module : module_of_) {
            if (module != 0) {
                core::connect(song_, module, target);
            }
        }
    }

    // Playing the file.

    void play() {
        // The line on which each row was played first.
        std::vector<std::int64_t> first_line(file_.orders.size() * formats::max_xm_rows, -1);
        std::size_t order = 0;
        std::uint32_t row = 0;
        bool jumped = true;
        while (true) {
            if (order >= file_.orders.size()) {
                order = file_.restart < file_.orders.size() ? file_.restart : 0;
            }
            const std::size_t pattern = file_.orders[order];
            const std::uint32_t rows =
                pattern < file_.patterns.size() ? file_.patterns[pattern].rows : 64;
            row = row < rows ? row : 0;
            auto& first = first_line[order * formats::max_xm_rows + row];
            if (first >= 0) {
                song_.restart_line = static_cast<std::int32_t>(first);
                return;
            }
            if (lines_ >= max_lines || events_ >= max_events) {
                issues_.add(IssueKind::unsupported, "The song is too long, so its end is left out",
                            0);
                return;
            }
            first = static_cast<std::int64_t>(lines_);
            if (jumped) {
                segments_.push_back({pattern, lines_, 0, {}});
                jumped = false;
                for (auto& channel : channels_) {
                    channel.loop_row = 0;
                    channel.loops_left = 0;
                }
            }
            const auto flow = play_row(pattern, row);
            if (flow.loop_to) {
                // These rows are played again on purpose.
                for (auto r = std::min(*flow.loop_to, row); r <= row; ++r) {
                    first_line[order * formats::max_xm_rows + r] = -1;
                }
                row = *flow.loop_to;
            } else if (flow.order || flow.row) {
                order = flow.order.value_or(order + 1);
                row = flow.row.value_or(0);
                jumped = true;
            } else if (++row >= rows) {
                ++order;
                row = 0;
                jumped = true;
            }
        }
    }

    struct Flow {
        std::optional<std::size_t> order;
        std::optional<std::uint32_t> row;
        std::optional<std::uint32_t> loop_to; ///< In the same pattern.
    };

    Flow play_row(std::size_t pattern, std::uint32_t row) {
        Flow flow;
        std::int32_t repeats = 0;
        // What concerns the whole song counts for all channels of the row.
        for (std::uint32_t c = 0; c < file_.channels; ++c) {
            const auto cell = file_.cell(pattern, row, c);
            const std::int32_t value = cell.parameter;
            if (cell.effect == xm_tempo && value != 0) {
                (value < 32 ? speed_ : bpm_) = value;
                (value < 32 ? sets_speed_ : sets_bpm_) = true;
            } else if (cell.effect == xm_jump) {
                flow.order = static_cast<std::size_t>(value);
                flow.row = 0;
            } else if (cell.effect == xm_break) { // Written in decimal digits.
                flow.row = static_cast<std::uint32_t>(high_digit(value) * 10 + low_digit(value));
            } else if (cell.effect == xm_extended && high_digit(value) == xm_loop) {
                loop(channels_[c], low_digit(value), row, flow);
            } else if (cell.effect == xm_extended && high_digit(value) == xm_repeat_row) {
                repeats = low_digit(value);
            }
        }
        for (std::int32_t i = 0; i <= repeats; ++i) {
            begin_line(pattern);
            for (std::uint32_t c = 0; c < file_.channels; ++c) {
                auto cell = file_.cell(pattern, row, c);
                if (i > 0) {
                    cell = going_on(cell);
                }
                play_cell(c, cell);
            }
            end_line();
        }
        return flow;
    }

    static void loop(Channel& channel, std::int32_t count, std::uint32_t row, Flow& flow) {
        if (count == 0) {
            channel.loop_row = row;
        } else if (channel.loops_left == 0) {
            channel.loops_left = count;
            flow.loop_to = channel.loop_row;
        } else if (--channel.loops_left > 0) {
            flow.loop_to = channel.loop_row;
        }
    }

    /// What is left of a cell when its row is repeated: that which works on every tick.
    static XmCell going_on(XmCell cell) {
        cell.note = 0;
        cell.instrument = 0;
        switch (cell.volume >> 4U) {
        case 0x6:
        case 0x7:
        case 0xB:
        case 0xD:
        case 0xE:
        case 0xF:
            break;
        default:
            cell.volume = 0;
            break;
        }
        switch (cell.effect) {
        case xm_arpeggio:
        case xm_slide_up:
        case xm_slide_down:
        case xm_slide_to_note:
        case xm_vibrato:
        case xm_slide_to_note_and_volume:
        case xm_vibrato_and_volume:
        case xm_volume_slide:
        case xm_global_volume_slide:
        case xm_panning_slide:
            break;
        default:
            cell.effect = 0;
            cell.parameter = 0;
            break;
        }
        return cell;
    }

    void begin_line(std::size_t pattern) {
        if (segments_.back().lines >= max_pattern_lines) {
            segments_.push_back({pattern, lines_, 0, {}});
        }
        song_events_ = 0;
        if (std::exchange(sets_speed_, false)) {
            place_for_song({.effect = speed, .value = static_cast<std::uint16_t>(speed_)});
        }
        if (std::exchange(sets_bpm_, false)) {
            place_for_song({.effect = set_bpm, .value = static_cast<std::uint16_t>(bpm_)});
        }
    }

    void end_line() {
        if (global_volume_ != sent_global_volume_ && amplifier_ != 0) {
            place_for_song({.module = static_cast<std::uint16_t>(amplifier_ + 1),
                            .controller = volume_controller,
                            .value = static_cast<std::uint16_t>(global_volume_ * amplifier_unit)});
        }
        sent_global_volume_ = global_volume_;
        ++segments_.back().lines;
        ++lines_;
    }

    void place(std::size_t channel, std::size_t voice, std::size_t depth, const NoteEvent& event) {
        auto& segment = segments_.back();
        segment.events.push_back(
            {static_cast<std::uint16_t>(segment.lines), static_cast<std::uint16_t>(channel),
             static_cast<std::uint8_t>(voice), static_cast<std::uint8_t>(depth), event});
        ++events_;
    }

    /// Behind all channels, on a track for each event of the line.
    void place_for_song(const NoteEvent& event) { place(file_.channels, 0, song_events_++, event); }

    // Cells.

    /// Changes a pitch as a slide does. Upwards is positive.
    [[nodiscard]] double slide(const Channel& channel, double pitch, double units) const {
        if (file_.linear_slides) {
            return std::clamp(pitch + units / 16, 0.0, highest_pitch);
        }
        const double period = std::max(period_of(channel, pitch) - units, 1.0);
        return std::clamp(middle_pitch - channel.tuning + 12 * std::log2(middle_period / period),
                          0.0, highest_pitch);
    }

    [[nodiscard]] static double period_of(const Channel& channel, double pitch) {
        return middle_period * std::exp2((middle_pitch - pitch - channel.tuning) / 12);
    }

    /// Our depth of a vibrato, in 1/64 semitone.
    [[nodiscard]] std::int32_t vibrato_depth(const Channel& channel) const {
        const std::int32_t depth = channel.memory.vibrato_depth;
        if (depth == 0 || file_.linear_slides) {
            return depth * 8;
        }
        const double period = period_of(channel, channel.pitch);
        const double semitones = 12 * std::log2((period + 2 * depth) / period);
        return std::clamp(static_cast<std::int32_t>(std::lround(semitones * 64)), 1, 255);
    }

    /// The parameter, or the last one that wasn't 0.
    static std::int32_t recall(std::int32_t& memory, std::int32_t value) {
        if (value != 0) {
            memory = value;
        }
        return memory;
    }

    /// As above, for effects that ProTracker doesn't remember.
    [[nodiscard]] std::int32_t recall_in_xm(std::int32_t& memory, std::int32_t value) const {
        return file_.from_mod ? value : recall(memory, value);
    }

    /// What a cell does to a channel. Changes per tick begin with the second tick.
    struct Actions {
        double fine_slide = 0; ///< Units of slide(), once.
        double slide = 0;      ///< Per tick.
        double finetune = 0;   ///< In semitones.
        bool to_note = false;
        bool vibrato = false;
        std::int32_t volume_slide = 0;  ///< Per tick.
        std::int32_t panning_slide = 0; ///< Per tick.
        std::int32_t arpeggio = 0;
        std::int32_t offset = 0;
        std::int32_t retrigger = 0;
        std::int32_t delay = 0;
        std::optional<std::int32_t> cut;     ///< The tick.
        std::optional<std::int32_t> key_off; ///< The tick.
    };

    void set_volume(Channel& channel, std::int32_t volume) {
        channel.volume = std::clamp(volume, 0, full_volume);
    }
    void set_panning(Channel& channel, std::int32_t panning) {
        channel.panning = std::clamp(panning, 0, 255);
    }

    void read_volume_column(Channel& channel, std::int32_t column, Actions& actions) {
        const auto value = low_digit(column);
        switch (high_digit(column)) {
        case 0x1:
        case 0x2:
        case 0x3:
        case 0x4:
        case 0x5:
            set_volume(channel, column - 0x10);
            break;
        case 0x6:
            actions.volume_slide -= value;
            break;
        case 0x7:
            actions.volume_slide += value;
            break;
        case 0x8:
            set_volume(channel, channel.volume - value);
            break;
        case 0x9:
            set_volume(channel, channel.volume + value);
            break;
        case 0xA:
            recall(channel.memory.vibrato_speed, value);
            break;
        case 0xB:
            recall(channel.memory.vibrato_depth, value);
            actions.vibrato = true;
            break;
        case 0xC:
            set_panning(channel, value * 17);
            break;
        case 0xD:
            actions.panning_slide -= value;
            break;
        case 0xE:
            actions.panning_slide += value;
            break;
        case 0xF:
            recall(channel.memory.to_note, value * 16);
            actions.to_note = true;
            break;
        default:
            break;
        }
    }

    void read_effect(Channel& channel, const XmCell& cell, Actions& actions) {
        auto& memory = channel.memory;
        const std::int32_t value = cell.parameter;
        switch (cell.effect) {
        case xm_arpeggio:
            actions.arpeggio = value;
            break;
        case xm_slide_up:
            actions.slide += recall_in_xm(memory.up, value);
            break;
        case xm_slide_down:
            actions.slide -= recall_in_xm(memory.down, value);
            break;
        case xm_slide_to_note:
            recall(memory.to_note, value);
            actions.to_note = true;
            break;
        case xm_vibrato:
            recall(memory.vibrato_speed, high_digit(value));
            recall(memory.vibrato_depth, low_digit(value));
            actions.vibrato = true;
            break;
        case xm_slide_to_note_and_volume:
        case xm_vibrato_and_volume:
        case xm_volume_slide:
            actions.to_note = actions.to_note || cell.effect == xm_slide_to_note_and_volume;
            actions.vibrato = actions.vibrato || cell.effect == xm_vibrato_and_volume;
            actions.volume_slide += slide_of(recall_in_xm(memory.volume, value));
            break;
        case xm_panning:
            set_panning(channel, value);
            break;
        case xm_offset:
            actions.offset = recall(memory.offset, value);
            break;
        case xm_volume:
            set_volume(channel, value);
            break;
        case xm_extended:
            read_extended_effect(channel, high_digit(value), low_digit(value), actions);
            break;
        case xm_global_volume:
            global_volume_ = std::min(value, full_volume);
            break;
        case xm_global_volume_slide:
            global_volume_ = std::clamp(
                global_volume_ + slide_of(recall(memory.global_volume, value)) * (speed_ - 1), 0,
                full_volume);
            break;
        case xm_key_off:
            actions.key_off = value;
            break;
        case xm_panning_slide:
            actions.panning_slide += slide_of(recall(memory.panning, value));
            break;
        case xm_retrigger:
            // The first digit changes the volume; 0 and 8 leave it as it is.
            if ((high_digit(value) & 7) != 0) {
                leave_out("Changes of the volume when notes are repeated are left out");
            }
            actions.retrigger = recall(memory.retrigger, low_digit(value));
            break;
        case xm_extra_fine_slide:
            if (high_digit(value) == 1) {
                actions.fine_slide += recall(memory.extra_fine_up, low_digit(value)) / 4.0;
            } else if (high_digit(value) == 2) {
                actions.fine_slide -= recall(memory.extra_fine_down, low_digit(value)) / 4.0;
            }
            break;
        case xm_tremolo:
            leave_out("Tremolo is left out");
            break;
        case xm_tremor:
            leave_out("Tremor is left out");
            break;
        case xm_envelope_position:
            leave_out("Changes of the place in an envelope are left out");
            break;
        case xm_jump:
        case xm_break:
        case xm_tempo:
            break; // See play_row().
        default:
            leave_out("Some unknown effects are left out");
            break;
        }
    }

    void read_extended_effect(Channel& channel, std::int32_t effect, std::int32_t value,
                              Actions& actions) {
        auto& memory = channel.memory;
        switch (effect) {
        case xm_fine_slide_up:
            actions.fine_slide += recall_in_xm(memory.fine_up, value);
            break;
        case xm_fine_slide_down:
            actions.fine_slide -= recall_in_xm(memory.fine_down, value);
            break;
        case xm_glissando:
            if (value != 0) {
                leave_out("Slides in semitones are smooth here");
            }
            break;
        case xm_vibrato_shape:
            if (value != 0) {
                leave_out("Vibrato is always a sine here");
            }
            break;
        case xm_finetune: {
            // MOD files store it with a sign, and XM files from the lowest value up.
            const auto eighths = !file_.from_mod ? value - 8 : value >= 8 ? value - 16 : value;
            if (channel.sample != nullptr) {
                actions.finetune = eighths / 8.0 - channel.sample->finetune / 128.0;
            }
            break;
        }
        case xm_coarse_panning:
            set_panning(channel, value * 17);
            break;
        case xm_retrigger_note:
            actions.retrigger = value;
            break;
        case xm_fine_volume_up:
            set_volume(channel, channel.volume + recall_in_xm(memory.fine_volume_up, value));
            break;
        case xm_fine_volume_down:
            set_volume(channel, channel.volume - recall_in_xm(memory.fine_volume_down, value));
            break;
        case xm_cut:
            actions.cut = value;
            break;
        case xm_delay:
            actions.delay = value;
            break;
        default: // Loops and repeated rows belong to play_row(), and a filter to the Amiga.
            break;
        }
    }

    void leave_out(const char* what) { issues_.add(IssueKind::unsupported, what, 0); }

    void play_cell(std::uint32_t number, const XmCell& cell) {
        auto& channel = channels_[number];
        if (cell == XmCell{} && !channel.displaced) {
            return;
        }
        const bool delayed = cell.effect == xm_extended && high_digit(cell.parameter) == xm_delay;
        if (delayed && low_digit(cell.parameter) >= speed_) {
            return; // It would come after the end of its row.
        }
        const bool slides = cell.effect == xm_slide_to_note ||
                            cell.effect == xm_slide_to_note_and_volume || cell.volume >= 0xF0;
        const bool has_note = cell.note >= 1 && cell.note <= XmCell::last_note;
        const bool starts = has_note && !(slides && channel.module != 0 && !channel.released);
        const std::int32_t wait = delayed ? low_digit(cell.parameter) : 0;

        CellBuilder cells;
        if (cell.instrument != 0) {
            channel.instrument = cell.instrument - std::size_t{1};
        }
        if (starts) {
            end_old_note(number, wait);
            if (!start_note(channel, cell.note, cells.main)) {
                return; // Silence.
            }
        }
        if (cell.instrument != 0 && channel.sample != nullptr) {
            channel.volume = channel.sample->volume;
            if (!file_.from_mod) {
                channel.panning = channel.sample->panning;
            }
        }
        if (cell.note == XmCell::note_off) {
            cells.main.note = NoteEvent::note_off;
            channel.released = true;
        }
        if (has_note && !starts) {
            channel.target = cell.note - 1;
        }

        Actions actions;
        read_volume_column(channel, cell.volume, actions);
        read_effect(channel, cell, actions);
        write_cell(channel, starts, actions, cells);
        if (channel.module == 0) {
            return; // Nothing sounds, so there is nothing to change.
        }
        if (cells.main != NoteEvent{}) {
            place(number, channel.voice, 0, cells.main);
        }
        for (std::size_t i = 0; i < cells.more().size(); ++i) {
            place(number, channel.voice, i + 1, cells.more()[i]);
        }
    }

    /// In a tracker, a new note cuts the old one of its channel. Here it is only released, and may
    /// go on for long. So the new note takes other tracks, and the old one becomes silent.
    void end_old_note(std::uint32_t number, std::int32_t wait) {
        auto& channel = channels_[number];
        if (channel.module == 0 || !channel.rings) {
            return;
        }
        NoteEvent end{.note = NoteEvent::note_off, .velocity = velocity_of(0)};
        if (wait != 0) {
            end.effect = delay;
            end.value = static_cast<std::uint16_t>(wait);
        }
        place(number, channel.voice, 0, end);
        channel.voice ^= 1U;
    }

    /// False if there is no such sample. The channel is silent then.
    bool start_note(Channel& channel, std::uint8_t note, NoteEvent& event) {
        const auto slot = channel.instrument && *channel.instrument < module_of_.size()
                              ? module_of_[*channel.instrument]
                              : 0;
        const formats::XiSample* sample = nullptr;
        if (slot != 0) {
            const auto& instrument = file_.instruments[*channel.instrument];
            const std::size_t place = instrument.sample_of_note[note - std::size_t{1}];
            if (place < instrument.samples.size() && !instrument.samples[place].values.empty()) {
                sample = &instrument.samples[place];
            }
        }
        if (sample == nullptr) {
            silence(channel);
            return false;
        }
        const auto& envelope = file_.instruments[*channel.instrument].volume_envelope;
        channel.rings = envelope.on && !envelope.points.empty();
        channel.sample = sample;
        channel.module = slot;
        channel.tuning = sample->relative_note + sample->finetune / 128.0;
        channel.pitch = note - 1;
        channel.target = channel.pitch;
        channel.displaced = false;
        channel.released = false;
        channel.sent_volume = full_volume;
        channel.sent_panning = middle_panning;
        event.note = note;
        event.module = static_cast<std::uint16_t>(slot + 1);
        return true;
    }

    void silence(Channel& channel) {
        if (channel.module != 0 && !channel.rings) { // Otherwise end_old_note() has done it.
            place(static_cast<std::size_t>(&channel - channels_.data()), channel.voice, 0,
                  {.note = NoteEvent::note_off});
        }
        channel.module = 0;
        channel.sample = nullptr;
        channel.displaced = false;
    }

    void write_cell(Channel& channel, bool starts, const Actions& actions, CellBuilder& cells) {
        // Ticks after the first one of the row.
        const std::int32_t ticks = std::max(speed_ - 1 - actions.delay, 0);
        if (channel.module == 0) {
            channel.volume =
                std::clamp(channel.volume + actions.volume_slide * ticks, 0, full_volume);
            return;
        }
        if (actions.delay != 0) {
            cells.main.effect = delay;
            cells.main.value = static_cast<std::uint16_t>(actions.delay);
        }
        write_pitch(channel, starts, actions, ticks, cells);

        if (actions.cut && *actions.cut == 0) {
            channel.volume = 0;
        }
        if (channel.volume != channel.sent_volume) {
            cells.main.velocity = velocity_of(channel.volume);
            channel.sent_volume = channel.volume;
        }
        set_panning(channel, channel.panning + actions.panning_slide * ticks);
        write_panning(channel, actions.delay, cells);
        if (actions.delay != 0) {
            return; // Other effects would reach the note before.
        }

        if (actions.offset != 0 && starts) {
            cells.add_effect(sample_offset, actions.offset);
        }
        if (actions.volume_slide != 0 && ticks > 0) {
            // Velocities have four times as many steps.
            const auto step = std::min(std::abs(actions.volume_slide), 63) * 4;
            cells.add_effect(volume_slide, actions.volume_slide > 0 ? step << 8 : step);
            has_volume_slides_ = true;
            set_volume(channel, channel.volume + actions.volume_slide * ticks);
            channel.sent_volume = channel.volume;
        }
        if (actions.vibrato && channel.memory.vibrato_depth != 0) {
            // Both move by whole ticks, but the files leave out the first one of each row.
            const auto rate = std::clamp(channel.memory.vibrato_speed * ticks / 2,
                                         channel.memory.vibrato_speed != 0 ? 1 : 0, 255);
            cells.add_effect(vibrato, rate << 8 | vibrato_depth(channel));
            channel.displaced = true;
        }
        if (actions.arpeggio != 0) {
            auto first = high_digit(actions.arpeggio);
            auto second = low_digit(actions.arpeggio);
            if (!file_.from_mod && speed_ % 3 == 0) {
                std::swap(first, second); // FastTracker counts its ticks backwards.
            }
            cells.add_effect(arpeggio, first << 8 | second);
        }
        if (actions.retrigger != 0 && actions.retrigger < speed_) {
            cells.add_effect(retrigger, actions.retrigger);
        }
        if (actions.cut && *actions.cut > 0 && *actions.cut < speed_) {
            cells.add_effect(cut, cut_volume | *actions.cut);
            channel.volume = 0;
            channel.sent_volume = 0;
        }
        if (actions.key_off && *actions.key_off < speed_) {
            cells.add_effect(cut, *actions.key_off);
            channel.released = true;
        }
    }

    void write_pitch(Channel& channel, bool starts, const Actions& actions, std::int32_t ticks,
                     CellBuilder& cells) const {
        const double before = channel.pitch;
        double after = before + (starts ? actions.finetune : 0.0);
        if (actions.fine_slide != 0) {
            after = slide(channel, after, actions.fine_slide);
        }
        if (actions.slide != 0 && ticks > 0) {
            after = slide(channel, after, actions.slide * ticks);
        }
        if (actions.to_note && !starts && channel.memory.to_note != 0) {
            const double way = channel.memory.to_note * ticks;
            after = after < channel.target ? std::min(slide(channel, after, way), channel.target)
                                           : std::max(slide(channel, after, -way), channel.target);
        }
        channel.pitch = after;
        const double change = after - before;
        constexpr double least = 1.0 / 512;
        if (starts) {
            if (std::abs(change) < least || actions.delay != 0) {
                return;
            }
            const bool up = change > 0;
            if (actions.slide == 0) {
                cells.add_effect(up ? bend_up : bend_down,
                                 static_cast<std::int32_t>(std::lround(std::abs(change) * 256)));
            } else if (const auto rate = std::lround(std::abs(change) * 64 / speed_); rate != 0) {
                cells.add_effect(up ? slide_up : slide_down, static_cast<std::int32_t>(rate));
            }
            return;
        }
        // After a vibrato, the pitch has to be brought back.
        const bool returns = channel.displaced && !actions.vibrato;
        if ((std::abs(change) < least && !returns) || cells.main.note != 0 || actions.delay != 0) {
            return;
        }
        // To the exact pitch at the end of the line, so that nothing adds up.
        cells.main.note = NoteEvent::set_pitch;
        cells.main.module = static_cast<std::uint16_t>(channel.module + 1);
        cells.add_effect(slide_to_note,
                         modules::pitch_base - static_cast<std::int32_t>(std::lround(after * 256)));
        channel.displaced = channel.displaced && !returns;
    }

    void write_panning(Channel& channel, std::int32_t wait, CellBuilder& cells) {
        // That of the sample is added by the Sampler.
        const auto exact = middle_panning + channel.panning - channel.sample->panning;
        const auto panning = std::clamp(exact, 0, 2 * middle_panning);
        if (panning == channel.sent_panning) {
            return;
        }
        if (panning != exact) {
            leave_out("Some notes aren't as far to one side as they should be");
        }
        channel.sent_panning = panning;
        if (wait != 0) {
            // In 1/32 of the line, because the value is needed here.
            cells.main.effect =
                static_cast<std::uint8_t>(line_delay + std::max(wait * 32 / speed_, 1));
            cells.main.value = 0;
        }
        cells.add_controller(panning_controller, panning * (modules::automation_max / 256));
    }

    // Patterns.

    void add_patterns() {
        if (has_volume_slides_) {
            // In every pattern, so that the song can start anywhere.
            for (auto& segment : segments_) {
                std::uint8_t depth = 0;
                for (const auto& placed : segment.events) {
                    if (placed.line == 0 && placed.channel == file_.channels) {
                        ++depth;
                    }
                }
                segment.events.push_back(
                    {0,
                     static_cast<std::uint16_t>(file_.channels),
                     0,
                     depth,
                     {.effect = set_options, .value = no_volume_slide_on_first_tick}});
            }
        }
        lay_out();
        std::map<std::uint64_t, std::vector<std::pair<std::size_t, std::size_t>>> known;
        std::size_t cells = 0;
        for (std::size_t i = 0; i < segments_.size(); ++i) {
            const auto& segment = segments_[i];
            const auto x = static_cast<std::int32_t>(segment.start);
            auto& alike = known[hash(segment)];
            const auto same = std::ranges::find_if(alike, [&](const auto& entry) {
                const auto& other = segments_[entry.first];
                return other.source == segment.source && other.lines == segment.lines &&
                       other.events == segment.events;
            });
            if (same != alike.end()) {
                core::clone_pattern(song_, same->second, x, 0);
                continue;
            }
            cells += std::size_t{tracks_} * segment.lines;
            const auto slot = cells <= max_cells
                                  ? core::add_pattern(song_, make_pattern(segment), x, 0)
                                  : std::nullopt;
            if (!slot) {
                issues_.add(IssueKind::unsupported, "There is no room for some patterns", 0);
                continue;
            }
            alike.emplace_back(i, *slot);
        }
        if (lost_effects_ != 0) {
            issues_.add(IssueKind::unsupported, "There is no room for some effects", 0,
                        lost_effects_);
        }
    }

    static std::uint64_t hash(const Segment& segment) {
        std::uint64_t result = segment.source << 16U | segment.lines;
        const auto add = [&](std::uint64_t value) {
            result = (result ^ value) * 0x100000001B3U;
            result ^= result >> 29U;
        };
        for (const auto& [line, channel, voice, depth, event] : segment.events) {
            add(std::uint64_t{line} << 32U | std::uint64_t{channel} << 16U |
                std::uint64_t{voice} << 8U | depth);
            add(std::uint64_t{event.note} << 40U | std::uint64_t{event.velocity} << 32U |
                std::uint64_t{event.module} << 16U | std::uint64_t{event.controller} << 8U |
                event.effect);
            add(event.value);
        }
        return result;
    }

    /// Notes sound on from pattern to pattern, so a channel has the same tracks in all of them.
    void lay_out() {
        const std::size_t count = file_.channels + std::size_t{1};
        std::vector<std::uint32_t> widths(count, 1);
        widths.back() = 0;
        std::vector<std::uint32_t> voices(count, 1);
        for (const auto& segment : segments_) {
            for (const auto& placed : segment.events) {
                widths[placed.channel] =
                    std::max<std::uint32_t>(widths[placed.channel], placed.depth + 1U);
                voices[placed.channel] =
                    std::max<std::uint32_t>(voices[placed.channel], placed.voice + 1U);
            }
        }
        const auto total = [&] {
            std::uint32_t sum = 0;
            for (std::size_t c = 0; c < count; ++c) {
                sum += widths[c] * voices[c];
            }
            return sum;
        };
        while (total() > core::EditLimits::tracks) {
            const auto widest = std::ranges::max_element(widths.begin(), widths.end() - 1);
            if (*widest > 1) {
                --*widest;
            } else {
                std::ranges::fill(voices, 1U); // At most 128 channels, so this is enough.
            }
        }
        tracks_ = std::max(total(), 1U);
        std::uint32_t first = 0;
        for (std::size_t c = 0; c < count; ++c) {
            places_.push_back({first, widths[c], voices[c]});
            first += widths[c] * voices[c];
        }
    }

    core::Pattern make_pattern(const Segment& segment) {
        auto pattern = core::make_pattern(tracks_, segment.lines);
        pattern.name = std::format("Pattern {}", segment.source);
        pattern.icon = core::make_icon(static_cast<std::uint32_t>(segment.source));
        pattern.appearance |= core::Pattern::flag_keep_notes;
        for (const auto& [line, channel, voice, depth, event] : segment.events) {
            const auto& place = places_[channel];
            if (depth >= place.width) {
                ++lost_effects_;
                continue;
            }
            auto* const cell = core::cell(
                pattern, place.first + (voice < place.voices ? voice : 0U) * place.width + depth,
                line);
            // Without a second voice, the new note has to end the old one.
            if (cell != nullptr) {
                *cell = event;
            }
        }
        return pattern;
    }

    struct Place {
        std::uint32_t first = 0;
        std::uint32_t width = 1;
        std::uint32_t voices = 1;
    };

    const formats::XmSong& file_;
    formats::IssueList issues_;
    core::Project song_;
    std::vector<std::size_t> module_of_; ///< Slots by instrument, or 0.
    std::size_t amplifier_ = 0;          ///< Slot of the one for the global volume, or 0.
    std::vector<Channel> channels_;
    std::vector<Segment> segments_;
    std::size_t lines_ = 0;
    std::size_t events_ = 0;
    std::size_t song_events_ = 0; ///< On this line.
    std::int32_t speed_ = 6;
    std::int32_t bpm_ = 125;
    bool sets_speed_ = false; ///< On this row.
    bool sets_bpm_ = false;
    std::int32_t global_volume_ = full_volume;
    std::int32_t sent_global_volume_ = full_volume;
    bool has_volume_slides_ = false;
    std::vector<Place> places_; ///< By channel. The last one is for the whole song.
    std::uint32_t tracks_ = 1;
    std::size_t lost_effects_ = 0;
};

} // namespace

formats::ImportResult<core::Project> song_from_xm(const formats::XmSong& file) {
    return Importer(file).run();
}

} // namespace tracker::editor
