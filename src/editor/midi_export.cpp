#include "editor/midi_export.h"

#include "editor/midi_drums.h"
#include "editor/module_types.h"
#include "engine/sequencer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <map>
#include <optional>
#include <utility>

namespace tracker::editor {

namespace {

using engine::Sequencer;
using formats::MidiEvent;
using modules::EventType;

/// So that delays within a tick are exact.
constexpr std::uint16_t ticks_per_quarter = 24 * Sequencer::tick_parts;
/// About 46 hours at 125 BPM. No two events can be too far apart then.
constexpr std::uint64_t longest = formats::MidiLimits::delta;
constexpr std::uint32_t sample_rate = 44100; ///< Only to find the end of a song that repeats.
constexpr std::uint8_t volume = 7;
constexpr std::uint8_t panning = 10;

/// Writes down what the sequencer plays.
class Writer final : public engine::SequencerSink {
public:
    explicit Writer(const core::Project& project) : project_(project) {}

    std::uint64_t time = 0;

    void send(std::size_t module, const modules::Event& event) noexcept override {
        switch (event.type) {
        case EventType::note_on:
            start(module, event);
            break;
        case EventType::note_off:
            if (const auto found = notes_.find(event.note); found != notes_.end()) {
                finish(found->second);
                notes_.erase(found);
            }
            break;
        case EventType::pitch:
            ++slides_;
            break;
        case EventType::velocity:
            ++fades_;
            break;
        case EventType::all_notes_off:
        case EventType::stop:
            std::erase_if(notes_, [&](const auto& entry) {
                const bool ends = entry.second.module == module;
                if (ends) {
                    finish(entry.second);
                }
                return ends;
            });
            break;
        default:
            break;
        }
    }

    void send_to_all(const modules::Event& event) noexcept override {
        if (event.type == EventType::all_notes_off || event.type == EventType::stop) {
            finish_all();
        }
    }

    void automate(std::size_t module, std::uint8_t controller, std::uint16_t value, bool voice,
                  modules::NoteId note) noexcept override {
        auto* const track = track_of(module);
        if (track == nullptr) {
            ++controllers_;
            return;
        }
        if (!voice || note == 0) {
            for (const auto& [info, number] :
                 {std::pair{track->volume, volume}, std::pair{track->panning, panning}}) {
                if (info != nullptr && info->sunvox_number == controller) {
                    add(*track, MidiEvent::control_change, number,
                        control_value(*info, info->from_automation(value)));
                    return;
                }
            }
        }
        ++controllers_;
    }

    void change_flags(std::size_t /*module*/, std::uint32_t /*set*/,
                      std::uint32_t /*reset*/) noexcept override {}

    void finish_all() {
        for (const auto& [id, note] : notes_) {
            finish(note);
        }
        notes_.clear();
    }

    /// The tracks with notes, in the order of the modules.
    MidiExport take() {
        MidiExport result;
        std::size_t used = 0;
        for (auto& [module, track] : tracks_) {
            if (track && track->has_notes) {
                ++used;
                result.file.tracks.push_back(std::move(track->midi));
            }
        }
        if (used == 0) {
            result.error = "the song plays no notes";
            return result;
        }
        const auto note = [&](std::size_t count, const char* text) {
            if (count != 0) {
                result.notes.push_back(std::format("{} ({} times)", text, count));
            }
        };
        note(slides_, "Slides, arpeggios and vibrato are left out");
        note(fades_, "Changes of the velocity of a note that sounds are left out");
        note(controllers_, "Controllers other than volume and panning are left out");
        if (shares_channels_) {
            result.notes.emplace_back("MIDI has 16 channels, so some modules share one");
        }
        return result;
    }

    [[nodiscard]] bool full() const { return count_ >= formats::MidiLimits::events / 2; }

private:
    struct Track {
        formats::MidiTrack midi;
        std::uint8_t channel = 0;
        bool drums = false;
        bool has_notes = false;
        const modules::ControllerInfo* volume = nullptr;
        const modules::ControllerInfo* panning = nullptr;
    };
    struct Note {
        std::size_t module = 0;
        std::uint8_t key = 0;
        std::uint64_t number = 0; ///< To see whether another one took over its key.
    };

    void start(std::size_t module, const modules::Event& event) {
        auto* const track = track_of(module);
        if (track == nullptr || full()) {
            return;
        }
        track->has_notes = true;
        // With the module's tuning, as it is heard.
        const auto pitch = static_cast<int>(
            std::lround(static_cast<double>(modules::pitch_base - event.value) / 256.0));
        const auto key = static_cast<std::uint8_t>(
            track->drums ? general_midi_drums[static_cast<std::size_t>(std::max(pitch, 0) % 12)]
                         : std::clamp(pitch, 0, 127));
        auto& owner = owners_[track->channel][key];
        if (owner != 0) { // MIDI has only one of each key.
            add(*track, MidiEvent::note_off, key, 0);
        }
        owner = ++last_number_;
        notes_.insert_or_assign(event.note, Note{module, key, owner});
        const auto velocity =
            (event.velocity * 127 + modules::max_velocity / 2) / modules::max_velocity;
        add(*track, MidiEvent::note_on, key,
            static_cast<std::uint8_t>(std::clamp(velocity, 1, 127)));
    }

    void finish(const Note& note) {
        auto& track = *tracks_.at(note.module);
        if (auto& owner = owners_[track.channel][note.key]; owner == note.number) {
            owner = 0;
            add(track, MidiEvent::note_off, note.key, 0);
        }
    }

    void add(Track& track, std::uint8_t type, std::uint8_t first, std::uint8_t second) {
        track.midi.events.push_back({time, type, track.channel, first, second});
        ++count_;
    }

    /// The other way round than the import.
    static std::uint8_t control_value(const modules::ControllerInfo& info, std::int32_t value) {
        const double range = static_cast<double>(value - info.min) / (info.max - info.min);
        if (info.id == "panning") {
            return static_cast<std::uint8_t>(
                std::lround(range <= 0.5 ? range * 128.0 : 64.0 + (range - 0.5) * 126.0));
        }
        const double level = static_cast<double>(value) / info.initial;
        return static_cast<std::uint8_t>(
            std::clamp(std::lround(100.0 * std::sqrt(std::max(level, 0.0))), 0L, 127L));
    }

    /// Makes the track at the first use. Null if the module is muted or can't play.
    Track* track_of(std::size_t module) {
        if (const auto found = tracks_.find(module); found != tracks_.end()) {
            return found->second ? &*found->second : nullptr;
        }
        auto& entry = tracks_[module];
        if (module == 0 || !project_.has_module(static_cast<std::int64_t>(module)) ||
            (project_.modules[module]->flags & core::Module::flag_mute) != 0) {
            return nullptr;
        }
        const auto& source = *project_.modules[module];
        const auto* const type = find_module_type(source.type);
        if (type != nullptr && !type->descriptor->accepts_notes) {
            return nullptr; // Effects get no channel.
        }
        auto& track = entry.emplace();
        track.midi.name = source.name;
        track.drums = source.type == drum_type;
        if (track.drums) {
            track.channel = drum_channel;
            shares_channels_ = shares_channels_ || std::exchange(drums_used_, true);
        } else {
            track.channel = next_channel_;
            shares_channels_ = shares_channels_ || wrapped_;
            const int step = next_channel_ + 1 == drum_channel ? 2 : 1;
            next_channel_ = static_cast<std::uint8_t>((next_channel_ + step) % 16);
            wrapped_ = wrapped_ || next_channel_ == 0;
        }
        if (type == nullptr || type->descriptor->controllers_from_data) {
            return &track;
        }
        for (const auto& info : type->controllers) {
            const bool pans = info.id == "panning";
            if (info.sunvox_number == 0 || info.scaling != modules::Scaling::level ||
                (!pans && info.id != "volume") || info.initial <= 0) {
                continue;
            }
            (pans ? track.panning : track.volume) = &info;
            if (const auto value = controller_value(source, info); value != info.initial) {
                add(track, MidiEvent::control_change, pans ? panning : volume,
                    control_value(info, value));
            }
        }
        return &track;
    }

    const core::Project& project_;
    std::map<std::size_t, std::optional<Track>> tracks_; ///< By module.
    std::map<modules::NoteId, Note> notes_;              ///< Those that are held.
    std::array<std::array<std::uint64_t, 128>, 16> owners_{};
    std::uint64_t last_number_ = 0;
    std::size_t count_ = 0;
    std::size_t slides_ = 0;
    std::size_t fades_ = 0;
    std::size_t controllers_ = 0;
    std::uint8_t next_channel_ = 0;
    bool wrapped_ = false;
    bool drums_used_ = false;
    bool shares_channels_ = false;
};

std::optional<formats::MidiTimeSignature> signature_of(const core::Project& project) {
    const auto lines = static_cast<std::int64_t>(project.grid_beat) * project.ticks_per_line;
    for (std::uint8_t power = 0; power <= 5; ++power) {
        if (lines << power == 96 && project.grid_bar != 0 && project.grid_bar <= 255) {
            return formats::MidiTimeSignature{static_cast<std::uint8_t>(project.grid_bar), power};
        }
    }
    return std::nullopt;
}

} // namespace

MidiExport midi_from_song(const std::shared_ptr<const core::Project>& project) {
    Sequencer sequencer(project);
    const auto length = sequencer.song_length(sample_rate);
    Writer writer(*project);
    std::vector<formats::MidiTempo> tempos;
    std::uint64_t frames = 0; // With 8 fractional bits.
    std::int32_t bpm = 0;
    sequencer.start();
    while (true) {
        if (length.repeats && frames >> 8U >= length.frames) {
            sequencer.stop(writer); // It would never end.
            break;
        }
        const auto start = writer.time;
        sequencer.tick(writer);
        if (!sequencer.playing()) {
            break;
        }
        if (start + Sequencer::tick_parts > longest || writer.full()) {
            return {{}, "the song is too long for a MIDI file", {}};
        }
        if (sequencer.bpm() != bpm) {
            bpm = sequencer.bpm();
            // The file has three bytes for it.
            tempos.push_back({start, static_cast<std::uint32_t>(std::clamp(
                                         std::lround(60'000'000.0 / bpm), 1L, 0xFFFFFFL))});
        }
        while (sequencer.next_delay() < Sequencer::tick_parts) {
            writer.time = start + sequencer.next_delay();
            sequencer.play_delayed(writer);
        }
        writer.time = start + Sequencer::tick_parts;
        frames += engine::tick_length(sample_rate, bpm);
    }
    writer.finish_all();
    auto result = writer.take();
    if (!result.error.empty()) {
        return result;
    }
    result.file.ticks_per_quarter = ticks_per_quarter;
    result.file.length = writer.time;
    result.file.tempos = std::move(tempos);
    result.file.time_signature = signature_of(*project);
    if (!project->name.empty()) { // The name of the first track is that of the song.
        result.file.tracks.insert(result.file.tracks.begin(), {project->name, {}});
    }
    return result;
}

} // namespace tracker::editor
