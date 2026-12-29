#include "formats/sunvox_import.h"

#include "formats/chunk_reader.h"
#include "formats/project_check.h"

#include <algorithm>
#include <array>
#include <format>
#include <string_view>
#include <utility>

namespace tracker::formats {
namespace {

using core::ChunkId;
using core::Module;
using core::NoteEvent;
using core::Pattern;
using core::PatternClone;
using core::PatternSlot;
using core::Project;

constexpr std::size_t event_size = 8;

consteval ChunkId make_id(const char (&text)[5]) { return {text[0], text[1], text[2], text[3]}; }

constexpr ChunkId project_magic = make_id("SVOX");
constexpr ChunkId module_magic = make_id("SSYN");
constexpr ChunkId pattern_end = make_id("PEND");
constexpr ChunkId module_end = make_id("SEND");

// Documented chunks that hold editor state or MIDI settings. They are kept without a report,
// because leaving them out doesn't change how a song sounds.
constexpr std::array project_editor_chunks{make_id("MSCL"), make_id("MZOO"), make_id("MXOF"),
                                           make_id("MYOF"), make_id("LMSK"), make_id("CURL"),
                                           make_id("TIME"), make_id("SELS"), make_id("LGEN"),
                                           make_id("PATN"), make_id("PATT"), make_id("PATL")};
constexpr ChunkId module_editor_chunk = make_id("SVPR");

template <typename Range, typename Value>
bool contains(const Range& range, const Value& value) noexcept {
    return std::ranges::find(range, value) != std::ranges::end(range);
}

std::string id_text(const ChunkId& id) { return printable(std::string_view(id.data(), id.size())); }

/// Text up to the first zero byte.
std::string read_text(std::span<const std::byte> data) {
    std::string text;
    for (const auto byte : data) {
        const auto c = static_cast<char>(std::to_integer<unsigned char>(byte));
        if (c == '\0') {
            break;
        }
        text.push_back(c);
    }
    return text;
}

using ForeignChunks = std::vector<core::ForeignChunk>;

void keep(const Chunk& chunk, ForeignChunks& foreign) {
    foreign.push_back({chunk.id, {chunk.data.begin(), chunk.data.end()}});
}

void keep_unknown(const Chunk& chunk, ForeignChunks& foreign, IssueList& issues) {
    keep(chunk, foreign);
    issues.add(IssueKind::unknown, std::format("unknown chunk '{}'", id_text(chunk.id)),
               chunk.offset);
}

void keep_damaged(const Chunk& chunk, ForeignChunks& foreign, IssueList& issues) {
    keep(chunk, foreign);
    issues.damaged(std::format("chunk '{}' has an unexpected size", id_text(chunk.id)),
                   chunk.offset);
}

/// Reads a 32-bit value. A chunk of any other size is kept as it is and leaves `out` unchanged.
template <typename Integer>
bool read_integer(const Chunk& chunk, Integer& out, ForeignChunks& foreign, IssueList& issues) {
    static_assert(sizeof(Integer) == 4);
    if (chunk.data.size() != 4) {
        keep_damaged(chunk, foreign, issues);
        return false;
    }
    ByteReader reader(chunk.data);
    out = static_cast<Integer>(*reader.read_u32());
    return true;
}

template <typename Integer>
void read_integer(const Chunk& chunk, std::optional<Integer>& out, ForeignChunks& foreign,
                  IssueList& issues) {
    Integer value = 0;
    if (read_integer(chunk, value, foreign, issues)) {
        out = value;
    }
}

std::optional<core::Color> read_color(const Chunk& chunk, ForeignChunks& foreign,
                                      IssueList& issues) {
    if (chunk.data.size() != 3) {
        keep_damaged(chunk, foreign, issues);
        return std::nullopt;
    }
    ByteReader reader(chunk.data);
    core::Color color;
    color.red = *reader.read_u8();
    color.green = *reader.read_u8();
    color.blue = *reader.read_u8();
    return color;
}

std::vector<NoteEvent> read_events(std::span<const std::byte> data) {
    ByteReader reader(data);
    std::vector<NoteEvent> events(data.size() / event_size);
    for (auto& event : events) {
        event.note = *reader.read_u8();
        event.velocity = *reader.read_u8();
        // 1.3b had one byte here and a reserved one. Songs from newer versions with more than 255
        // modules use both.
        event.module = *reader.read_u16();
        event.effect = *reader.read_u8();
        event.controller = *reader.read_u8();
        event.value = *reader.read_u16();
    }
    return events;
}

/// Collects the chunks of one pattern slot.
class PatternBuilder {
public:
    explicit PatternBuilder(IssueList& issues) : issues_(&issues) {}

    [[nodiscard]] bool open() const noexcept { return open_; }

    /// False if the chunk isn't a pattern chunk.
    bool accept(const Chunk& chunk) {
        const auto integer = [&](auto& out) { read_integer(chunk, out, slot_.foreign, *issues_); };
        if (chunk.id == make_id("PDTA")) {
            events_ = chunk;
            has_pattern_ = true;
        } else if (chunk.id == make_id("PNME")) {
            pattern_.name = read_text(chunk.data);
        } else if (chunk.id == make_id("PCHN")) {
            integer(pattern_.tracks);
            has_pattern_ = true;
        } else if (chunk.id == make_id("PLIN")) {
            integer(pattern_.lines);
            has_pattern_ = true;
        } else if (chunk.id == make_id("PYSZ")) {
            integer(pattern_.height);
        } else if (chunk.id == make_id("PFLG")) {
            integer(pattern_.appearance);
        } else if (chunk.id == make_id("PICO")) {
            read_icon(chunk);
        } else if (chunk.id == make_id("PFGC")) {
            pattern_.foreground =
                read_color(chunk, slot_.foreign, *issues_).value_or(pattern_.foreground);
        } else if (chunk.id == make_id("PBGC")) {
            pattern_.background =
                read_color(chunk, slot_.foreign, *issues_).value_or(pattern_.background);
        } else if (chunk.id == make_id("PPAR")) {
            integer(source_);
        } else if (chunk.id == make_id("PFFF")) {
            integer(slot_.flags);
        } else if (chunk.id == make_id("PXXX")) {
            integer(slot_.x);
        } else if (chunk.id == make_id("PYYY")) {
            integer(slot_.y);
        } else {
            return false;
        }
        open_ = true;
        return true;
    }

    [[nodiscard]] ForeignChunks& foreign() noexcept { return slot_.foreign; }

    /// Returns the slot and starts the next one.
    PatternSlot finish(std::size_t offset) {
        if (source_ >= 0) {
            slot_.content = PatternClone{source_};
            if (events_) {
                keep(*events_, slot_.foreign);
                issues_->damaged("pattern clone with its own events", events_->offset);
            }
        } else if (has_pattern_) {
            finish_events();
            slot_.content = std::move(pattern_);
        } else if (open_) {
            issues_->damaged("pattern slot with neither a pattern nor a clone", offset);
        }
        auto slot = std::move(slot_);
        *this = PatternBuilder(*issues_);
        return slot;
    }

private:
    void read_icon(const Chunk& chunk) {
        std::array<std::byte, 32> icon{};
        if (chunk.data.size() != icon.size()) {
            keep_damaged(chunk, slot_.foreign, *issues_);
            return;
        }
        std::ranges::copy(chunk.data, icon.begin());
        pattern_.icon = icon;
    }

    void finish_events() {
        const bool too_large =
            pattern_.tracks > SunvoxLimits::tracks || pattern_.lines > SunvoxLimits::lines;
        const auto expected =
            too_large ? 0 : std::uint64_t{pattern_.tracks} * pattern_.lines * event_size;
        const auto actual = events_ ? events_->data.size() : 0;
        if (too_large || (expected == 0 && actual > 0)) {
            issues_->damaged(
                std::format("pattern of {} tracks and {} lines", pattern_.tracks, pattern_.lines),
                events_ ? events_->offset : 0);
            if (events_) {
                keep(*events_, slot_.foreign);
            }
            pattern_.tracks = 0;
            pattern_.lines = 0;
            return;
        }
        if (!events_) {
            return;
        }
        if (actual != expected) {
            issues_->damaged("pattern data doesn't match the pattern's size", events_->offset);
        }
        if (actual > expected) {
            // Keep the whole chunk, since the part that doesn't fit has no place in the model.
            keep(*events_, slot_.foreign);
        }
        const auto used = std::min<std::uint64_t>(actual, expected);
        pattern_.events = read_events(events_->data.first(static_cast<std::size_t>(used)));
    }

    IssueList* issues_;
    PatternSlot slot_;
    Pattern pattern_;
    std::optional<Chunk> events_;
    std::int32_t source_ = -1;
    bool has_pattern_ = false;
    bool open_ = false;
};

/// Collects the chunks of one module slot.
class ModuleBuilder {
public:
    explicit ModuleBuilder(IssueList& issues) : issues_(&issues) {}

    [[nodiscard]] bool open() const noexcept { return open_; }

    /// False if the chunk isn't a module chunk.
    bool accept(const Chunk& chunk) {
        const auto integer = [&](auto& out) {
            read_integer(chunk, out, module_.foreign, *issues_);
        };
        if (chunk.id == make_id("SFFF")) {
            integer(module_.flags);
        } else if (chunk.id == make_id("SNAM")) {
            module_.name = read_text(chunk.data);
        } else if (chunk.id == make_id("STYP")) {
            module_.type = read_text(chunk.data);
            type_offset_ = chunk.offset;
        } else if (chunk.id == make_id("SFIN")) {
            integer(module_.finetune);
        } else if (chunk.id == make_id("SREL")) {
            integer(module_.relative_note);
        } else if (chunk.id == make_id("SXXX")) {
            integer(module_.x);
        } else if (chunk.id == make_id("SYYY")) {
            integer(module_.y);
        } else if (chunk.id == make_id("SZZZ")) {
            integer(module_.layer);
        } else if (chunk.id == make_id("SSCL")) {
            integer(module_.scale);
        } else if (chunk.id == make_id("SCOL")) {
            if (const auto color = read_color(chunk, module_.foreign, *issues_)) {
                module_.color = color;
            }
        } else if (chunk.id == make_id("SMII")) {
            read_midi_notes(chunk);
        } else if (chunk.id == make_id("CMID")) {
            read_midi_controls(chunk);
        } else if (chunk.id == make_id("SMIN")) {
            module_.midi_output.port = read_text(chunk.data);
        } else if (chunk.id == make_id("SMIC") || chunk.id == make_id("SMIB") ||
                   chunk.id == make_id("SMIP")) {
            read_midi_output(chunk);
        } else if (chunk.id == make_id("SLNK")) {
            read_links(chunk, module_.inputs);
        } else if (chunk.id == make_id("SLnK")) {
            read_links(chunk, module_.input_ports);
        } else if (chunk.id == make_id("CVAL")) {
            // Always add one: the position is the controller's number.
            integer(module_.controllers.emplace_back(0));
        } else if (chunk.id == make_id("CHNK")) {
            integer(module_.data_slots);
        } else if (chunk.id == make_id("CHNM")) {
            std::uint32_t index = 0;
            if (read_integer(chunk, index, module_.foreign, *issues_)) {
                module_.data.push_back({index, {}, std::nullopt, std::nullopt});
                if (index >= module_.data_slots) {
                    issues_->damaged("module data number outside the declared range", chunk.offset);
                }
            }
        } else if (chunk.id == make_id("CHDT") || chunk.id == make_id("CHFF") ||
                   chunk.id == make_id("CHFR")) {
            read_data(chunk);
        } else if (chunk.id == module_editor_chunk) {
            read_picture(chunk);
            keep(chunk, module_.foreign); // It says more than we read.
        } else {
            return false;
        }
        open_ = true;
        return true;
    }

    [[nodiscard]] ForeignChunks& foreign() noexcept { return module_.foreign; }

    /// Returns the module, or nothing for an empty slot, and starts the next one.
    std::optional<Module> finish(std::size_t offset) {
        std::optional<Module> result;
        if (open_) {
            const bool output = (module_.flags & Module::flag_output) != 0;
            if (module_.type.empty()) {
                if (!output) {
                    issues_->damaged("module without a type", offset);
                }
            } else if (!is_planned_module(module_.type)) {
                issues_->add(IssueKind::unsupported,
                             std::format("module type '{}'", printable(module_.type)),
                             type_offset_);
            }
            result = std::move(module_);
        }
        *this = ModuleBuilder(*issues_);
        return result;
    }

private:
    void read_links(const Chunk& chunk, std::vector<std::int32_t>& out) {
        if (chunk.data.size() % 4 != 0) {
            keep_damaged(chunk, module_.foreign, *issues_);
            return;
        }
        ByteReader reader(chunk.data);
        out.clear();
        out.reserve(chunk.data.size() / 4);
        while (const auto link = reader.read_u32()) {
            out.push_back(static_cast<std::int32_t>(*link));
        }
    }

    /// Bit 0 means always, bit 6 never, and the five from bit 1 are the channel. SunVox's manual
    /// doesn't say so; the documentation of Radiant Voices does.
    void read_midi_notes(const Chunk& chunk) {
        using When = core::MidiNotes::When;
        constexpr std::uint32_t always = 1U << 0U;
        constexpr std::uint32_t never = 1U << 6U;
        constexpr std::uint32_t channel_mask = 0x1FU;
        std::uint32_t flags = 0;
        if (!read_integer(chunk, flags, module_.foreign, *issues_)) {
            return;
        }
        const core::MidiNotes notes{(flags & never) != 0    ? When::never
                                    : (flags & always) != 0 ? When::always
                                                            : When::selected,
                                    static_cast<std::uint8_t>((flags >> 1U) & channel_mask)};
        const bool known = (flags & ~(always | never | (channel_mask << 1U))) == 0;
        if (notes.valid()) {
            module_.midi_notes = notes;
        }
        if (!known || !notes.valid()) {
            keep(chunk, module_.foreign); // Something newer than we know.
        }
    }

    /// What MIDI messages do to the controllers, with 8 bytes for each: kind of message, channel,
    /// curve, nothing, u16 number, and the ends of the range in half percent. Radiant Voices
    /// documents all but the ends, which are a guess: in real files they are 0 and 200.
    void read_midi_controls(const Chunk& chunk) {
        constexpr std::size_t record_size = 8;
        constexpr std::uint8_t unset = 0;
        constexpr std::uint8_t control_change = 3;
        constexpr std::uint8_t linear = 0;
        constexpr std::uint32_t whole = 200;
        constexpr std::size_t most = 0xFF; // Controllers have numbers of one byte.
        if (chunk.data.size() % record_size != 0) {
            keep_damaged(chunk, module_.foreign, *issues_);
            return;
        }
        module_.midi_controls.clear();
        bool all_read = true;
        ByteReader reader(chunk.data);
        for (std::size_t i = 0; i < chunk.data.size() / record_size; ++i) {
            const auto kind = *reader.read_u8();
            const auto channel = *reader.read_u8();
            const auto curve = *reader.read_u8();
            static_cast<void>(reader.read_u8());
            const auto number = *reader.read_u16();
            const auto value = [&] {
                const auto end = std::min<std::uint32_t>(*reader.read_u8(), whole);
                return static_cast<std::uint16_t>(end * 0x8000U / whole);
            };
            const auto first = value();
            const auto last = value();
            if (kind == unset) {
                continue;
            }
            const core::MidiControl control{static_cast<std::uint8_t>(i + 1), channel,
                                            static_cast<std::uint8_t>(number), first, last};
            if (i < most && kind == control_change && curve == linear && number <= 0xFF &&
                control.valid()) {
                module_.midi_controls.push_back(control);
            } else if (std::exchange(all_read, false)) { // One report for a module is enough.
                issues_->add(IssueKind::unsupported,
                             std::format("MIDI message for controller {}", i + 1), chunk.offset);
            }
        }
        if (!all_read) {
            keep(chunk, module_.foreign);
        }
    }

    /// The channel, bank or program. Radiant Voices documents them, and says that channel 0 means
    /// all. A note needs one, so it becomes the first.
    void read_picture(const Chunk& chunk) {
        using Picture = core::ModulePicture;
        const auto bits = ByteReader(chunk.data).read_u32();
        if (!bits || chunk.data.size() != 4) {
            return;
        }
        // Points are what modules have if nobody has chosen anything, so they follow the view.
        constexpr std::array<std::optional<Picture>, 7> pictures{
            Picture::none,          std::nullopt,    Picture::oscilloscope, Picture::bars,
            Picture::mirrored_bars, Picture::stereo, Picture::stereo};
        const auto mode = *bits >> 8U & 0x1FU;
        module_.picture = mode < pictures.size() ? pictures.at(mode) : std::nullopt;
    }

    void read_midi_output(const Chunk& chunk) {
        std::int32_t value = 0;
        if (!read_integer(chunk, value, module_.foreign, *issues_)) {
            return;
        }
        auto output = module_.midi_output;
        const auto small = static_cast<std::int16_t>(std::clamp(value, -0x8000, 0x7FFF));
        if (chunk.id == make_id("SMIB")) {
            output.bank = small;
        } else if (chunk.id == make_id("SMIP")) {
            output.program = small;
        } else {
            // One that is too large becomes 0, which isn't valid.
            output.channel = static_cast<std::uint8_t>(
                value == 0 ? 1 : (value > 0 && value <= core::MidiOutput::channels ? value : 0));
        }
        if (output.valid()) {
            module_.midi_output = std::move(output);
        } else {
            keep(chunk, module_.foreign);
        }
    }

    void read_data(const Chunk& chunk) {
        if (module_.data.empty()) {
            keep(chunk, module_.foreign);
            issues_->damaged("module data without a number", chunk.offset);
            return;
        }
        auto& data = module_.data.back();
        if (chunk.id == make_id("CHDT")) {
            data.bytes.assign(chunk.data.begin(), chunk.data.end());
        } else {
            read_integer(chunk, chunk.id == make_id("CHFF") ? data.flags : data.sample_rate,
                         module_.foreign, *issues_);
        }
    }

    IssueList* issues_;
    Module module_;
    std::size_t type_offset_ = 0;
    bool open_ = false;
};

/// Marks what a module does differently because its song is old. SunVox decides that by the version
/// in which the song was begun.
void adapt_to_version(Module& module, std::uint32_t version) {
    // Up to these, a module of the type did something in another way, which an option turns on:
    // - LFO: automation of the frequency went from 1 to 2048 in every unit.
    // - Flanger: "Set LFO phase" didn't count for the beginning.
    // - Loop: automation of the length went to 256 in every unit.
    // See the options in lfo.cpp, flanger.cpp and loop.cpp. SunVox keeps no data for these
    // modules, so the block is ours.
    constexpr std::array<std::pair<std::string_view, std::uint32_t>, 3> last_versions{
        {{"LFO", 0x01090201}, {"Flanger", 0x010902FF}, {"Loop", 0x0200FFFF}}};
    const auto old = std::ranges::find(last_versions, std::string_view(module.type),
                                       &std::pair<std::string_view, std::uint32_t>::first);
    if (old != last_versions.end() && version <= old->second && module.data.empty()) {
        module.data.push_back({0, {std::byte{1}}, std::nullopt, std::nullopt});
        module.data_slots = std::max(module.data_slots, 1U);
    }
    /// See the options in the module's source. Again, SunVox keeps nothing in that block.
    struct OldBlock {
        std::string_view type;
        std::uint32_t block = 0;
        bool only_voices = false; ///< The order of voices is all that has changed.
    };
    constexpr std::array<OldBlock, 7> old_blocks{{{"Generator", 1},
                                                  {"SpectraVoice", 4},
                                                  {"Kicker", 0},
                                                  {"FM", 0},
                                                  {"Analog generator", 2, true},
                                                  {"FMX", 1, true},
                                                  {"Sampler", 0x180, true}}};
    if (const auto entry =
            std::ranges::find(old_blocks, std::string_view(module.type), &OldBlock::type);
        entry != old_blocks.end()) {
        constexpr std::uint32_t first_with_exact_times = 0x01090600;
        constexpr std::uint32_t first_with_single_volume = 0x02000005;
        constexpr std::uint32_t first_with_new_voices = 0x02010301;
        constexpr std::uint32_t first_after_the_archive =
            0x01000000;                                             // 1.3b's songs have 1 or 0x103.
        constexpr std::uint32_t first_with_weak_boost = 0x01070001; // Until the exact times.
        const bool generator = module.type == "Generator";
        const bool kicker = module.type == "Kicker";
        const bool fm = module.type == "FM";
        const std::uint32_t block = entry->block;
        unsigned options = 0;
        unsigned bit = 1;
        const auto add = [&](std::uint32_t first_version, std::uint32_t since = 0) {
            options |= version >= since && version < first_version ? bit : 0U;
            bit <<= 1U;
        };
        if (!fm && !entry->only_voices) {
            add(first_with_exact_times);
        }
        if (generator) {
            add(first_with_single_volume);
        }
        if (kicker) {
            add(first_with_exact_times, first_with_weak_boost);
        } else {
            // The instruments of 1.3b have the old order anyway.
            add(first_with_new_voices, module.type == "Sampler" ? first_after_the_archive : 0);
        }
        if (!entry->only_voices) {
            add(first_after_the_archive);
        }
        const auto place = std::ranges::find_if(
            module.data, [&](const auto& data) { return data.index >= block; });
        if (options != 0 && (place == module.data.end() || place->index != block)) {
            module.data.insert(
                place, {block, {static_cast<std::byte>(options)}, std::nullopt, std::nullopt});
            module.data_slots = std::max(module.data_slots, block + 1);
        }
    }
}

/// Reports a file that ends in the middle of a chunk.
void check_ending(const ChunkReader& reader, IssueList& issues) {
    if (reader.truncated()) {
        issues.damaged("the file is cut short", reader.offset());
    }
}

class ProjectImporter {
public:
    explicit ProjectImporter(std::span<const std::byte> file) : reader_(file) {}

    ImportResult<Project> run(std::uint32_t levels) {
        const auto magic = reader_.next();
        if (!magic || magic->id != project_magic || !magic->data.empty()) {
            return {std::nullopt, "not a SunVox song", {}};
        }
        while (const auto chunk = reader_.next()) {
            if (!accept(*chunk)) {
                return {std::nullopt, "the file has too many patterns or modules", issues_.take()};
            }
        }
        check_ending(reader_, issues_);
        const auto end = reader_.offset();
        if (pattern_.open()) {
            issues_.damaged("the last pattern isn't finished", end);
            project_.patterns.push_back(pattern_.finish(end));
        }
        if (module_.open()) {
            issues_.damaged("the last module isn't finished", end);
            project_.modules.push_back(module_.finish(end));
        }
        project_.whole_tick_delays = true; // SunVox 2.1.4d does that with songs of any version.
        // Songs from before the second number existed only have the first.
        const auto begun = project_.base_version != 0 ? project_.base_version : project_.version;
        for (auto& module : project_.modules) {
            if (module) {
                adapt_to_version(*module, begun);
            }
        }
        check_project(project_, issues_, levels);
        return {std::move(project_), {}, issues_.take()};
    }

private:
    /// False if the file exceeds a limit.
    bool accept(const Chunk& chunk) {
        if (chunk.id == pattern_end) {
            if (project_.patterns.size() >= SunvoxLimits::slots) {
                return false;
            }
            project_.patterns.push_back(pattern_.finish(chunk.offset));
        } else if (chunk.id == module_end) {
            if (project_.modules.size() >= SunvoxLimits::slots) {
                return false;
            }
            project_.modules.push_back(module_.finish(chunk.offset));
        } else if (!accept_project_chunk(chunk) && !pattern_.accept(chunk) &&
                   !module_.accept(chunk)) {
            // An unknown chunk belongs to whichever slot is open.
            keep_unknown(chunk,
                         module_.open()    ? module_.foreign()
                         : pattern_.open() ? pattern_.foreign()
                                           : project_.foreign,
                         issues_);
        }
        return true;
    }

    bool accept_project_chunk(const Chunk& chunk) {
        const auto integer = [&](auto& out) {
            return read_integer(chunk, out, project_.foreign, issues_);
        };
        if (chunk.id == make_id("VERS")) {
            integer(project_.version);
        } else if (chunk.id == make_id("BVER")) {
            integer(project_.base_version);
        } else if (chunk.id == make_id("FLGS")) {
            integer(project_.flags);
            if (const auto unknown = project_.flags & ~Project::flag_supertracks; unknown != 0) {
                issues_.add(IssueKind::unknown, std::format("project flags {:X}", unknown),
                            chunk.offset);
            }
        } else if (chunk.id == make_id("NAME")) {
            project_.name = read_text(chunk.data);
        } else if (chunk.id == make_id("BPM ")) {
            read_tempo(chunk, project_.bpm);
        } else if (chunk.id == make_id("SPED")) {
            read_tempo(chunk, project_.ticks_per_line);
        } else if (chunk.id == make_id("REPS")) {
            integer(project_.restart_line);
        } else if (chunk.id == make_id("GVOL")) {
            integer(project_.global_volume);
        } else if (chunk.id == make_id("TGRD")) {
            read_grid(chunk, project_.grid_beat, 1);
        } else if (chunk.id == make_id("TGD2")) {
            read_grid(chunk, project_.grid_bar, 0);
        } else if (chunk.id == make_id("SFGS")) {
            integer(project_.sync);
        } else if (contains(project_editor_chunks, chunk.id)) {
            keep(chunk, project_.foreign);
        } else {
            return false;
        }
        return true;
    }

    /// The engine divides by these, so they must be positive.
    void read_tempo(const Chunk& chunk, std::int32_t& out) {
        std::int32_t value = 0;
        if (!read_integer(chunk, value, project_.foreign, issues_)) {
            return;
        }
        if (value < 1 || value > 65535) {
            keep(chunk, project_.foreign);
            issues_.damaged(std::format("'{}' is {}; using {}", id_text(chunk.id), value, out),
                            chunk.offset);
            return;
        }
        out = value;
    }

    /// It only matters to editors, so a number that makes no sense is kept without a report.
    void read_grid(const Chunk& chunk, std::uint32_t& out, std::uint32_t lowest) {
        std::uint32_t value = 0;
        if (!read_integer(chunk, value, project_.foreign, issues_)) {
            return;
        }
        if (value < lowest || value > Project::max_grid) {
            keep(chunk, project_.foreign);
            return;
        }
        out = value;
    }

    ChunkReader reader_;
    IssueList issues_;
    Project project_;
    PatternBuilder pattern_{issues_};
    ModuleBuilder module_{issues_};
};

} // namespace

SunvoxFileType detect_sunvox_file(std::span<const std::byte> file) noexcept {
    const auto magic = ChunkReader(file).next();
    if (magic && magic->data.empty()) {
        if (magic->id == project_magic) {
            return SunvoxFileType::project;
        }
        if (magic->id == module_magic) {
            return SunvoxFileType::module;
        }
    }
    return SunvoxFileType::unrecognised;
}

ImportResult<Project> import_sunvox(std::span<const std::byte> file, std::uint32_t levels) {
    return ProjectImporter(file).run(levels);
}

ImportResult<SunvoxModuleFile> import_sunsynth(std::span<const std::byte> file) {
    if (detect_sunvox_file(file) != SunvoxFileType::module) {
        return {std::nullopt, "not a SunVox module", {}};
    }
    ChunkReader reader(file);
    static_cast<void>(reader.next()); // The magic chunk.
    IssueList issues;
    ModuleBuilder builder(issues);
    SunvoxModuleFile result;
    std::optional<Module> module;
    while (const auto chunk = reader.next()) {
        if (module) {
            keep(*chunk, module->foreign);
            issues.damaged("data after the end of the module", chunk->offset);
        } else if (chunk->id == module_end) {
            module = builder.finish(chunk->offset);
            if (!module) {
                break;
            }
        } else if (chunk->id == make_id("VERS")) {
            read_integer(*chunk, result.version, builder.foreign(), issues);
        } else if (!builder.accept(*chunk)) {
            keep_unknown(*chunk, builder.foreign(), issues);
        }
    }
    check_ending(reader, issues);
    if (!module && builder.open()) {
        issues.damaged("the module isn't finished", reader.offset());
        module = builder.finish(reader.offset());
    }
    if (!module) {
        return {std::nullopt, "the file contains no module", issues.take()};
    }
    adapt_to_version(*module, result.version);
    check_song_inside(*module, issues, check_all_songs);
    result.module = std::move(*module);
    return {std::move(result), {}, issues.take()};
}

} // namespace tracker::formats
