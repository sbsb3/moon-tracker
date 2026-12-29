#include "formats/midi_file.h"

#include "formats/byte_reader.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace tracker::formats {

namespace {

enum Meta : std::uint8_t {
    track_name = 0x03,
    end_of_track = 0x2F,
    set_tempo = 0x51,
    time_signature = 0x58,
};

constexpr std::uint8_t system_exclusive = 0xF0;
constexpr std::uint8_t system_exclusive_more = 0xF7;
constexpr std::uint8_t meta_event = 0xFF;

/// MIDI files have the highest byte first.
std::uint32_t big_endian(std::span<const std::byte> bytes) {
    std::uint32_t value = 0;
    for (const auto byte : bytes) {
        value = value << 8U | std::to_integer<std::uint32_t>(byte);
    }
    return value;
}

bool has_id(std::span<const std::byte> bytes, std::string_view id) {
    return bytes.size() >= id.size() &&
           std::equal(id.begin(), id.end(), bytes.begin(), [](char expected, std::byte byte) {
               return std::to_integer<char>(byte) == expected;
           });
}

/// A number of up to four bytes, with seven bits in each.
std::optional<std::uint32_t> read_length(ByteReader& reader) {
    std::uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
        const auto byte = reader.read_u8();
        if (!byte) {
            return std::nullopt;
        }
        value = value << 7U | (*byte & 0x7FU);
        if ((*byte & 0x80U) == 0) {
            return value;
        }
    }
    return std::nullopt;
}

struct Division {
    std::uint16_t ticks_per_quarter = 0; ///< 0 if it makes no sense.
    std::uint32_t tempo = 0;             ///< If the file counts frames, or else 0.
};

Division read_division(std::uint32_t value) {
    if ((value & 0x8000U) == 0) {
        return {static_cast<std::uint16_t>(value), 0};
    }
    const std::uint32_t frames = 256 - (value >> 8U);
    const std::uint32_t parts = value & 0xFFU;
    switch (frames) {
    case 24:
    case 25:
    case 30:
        return {static_cast<std::uint16_t>(frames * parts), 1'000'000};
    case 29: // Stands for 30 / 1.001.
        return {static_cast<std::uint16_t>(30 * parts), 1'001'000};
    default:
        return {};
    }
}

class MidiReader {
public:
    ImportResult<MidiFile> run(std::span<const std::byte> bytes) {
        if (!is_midi_file(bytes)) {
            return {std::nullopt, "this isn't a MIDI file", {}};
        }
        ByteReader reader(bytes);
        static_cast<void>(reader.read_bytes(4));
        const auto size = read_u32(reader);
        const auto header = size && *size >= 6 ? reader.read_bytes(*size) : std::nullopt;
        if (!header) {
            return {std::nullopt, "the header is damaged", {}};
        }
        const auto kind = big_endian(header->subspan(0, 2));
        const auto division = read_division(big_endian(header->subspan(4, 2)));
        if (division.ticks_per_quarter == 0) {
            return {std::nullopt, "the header has no valid unit of time", {}};
        }
        file_.ticks_per_quarter = division.ticks_per_quarter;
        fixed_tempo_ = division.tempo != 0;
        if (fixed_tempo_) {
            file_.tempos.push_back({0, division.tempo});
        }
        if (kind > 1) {
            issues_.add(IssueKind::unsupported,
                        "The tracks are songs of their own, but play together here", 8);
        }
        read_chunks(reader);
        if (big_endian(header->subspan(2, 2)) > file_.tracks.size()) {
            issues_.damaged("Some tracks are missing", 10);
        }
        // They can come from several tracks.
        std::ranges::stable_sort(file_.tempos, {}, &MidiTempo::time);
        return {std::move(file_), {}, issues_.take()};
    }

private:
    static std::optional<std::uint32_t> read_u32(ByteReader& reader) {
        const auto bytes = reader.read_bytes(4);
        return bytes ? std::optional(big_endian(*bytes)) : std::nullopt;
    }

    void read_chunks(ByteReader& reader) {
        while (reader.remaining() >= 8 && !full_) {
            const auto start = reader.position();
            const auto id = *reader.read_bytes(4);
            const std::size_t size = *read_u32(reader);
            if (size > reader.remaining()) {
                issues_.damaged("The file is cut short", start);
            }
            const auto offset = reader.position();
            const auto data = *reader.read_bytes(std::min(size, reader.remaining()));
            if (!has_id(id, "MTrk")) {
                continue; // The standard says so.
            }
            if (file_.tracks.size() == MidiLimits::tracks) {
                issues_.add(IssueKind::unsupported, "There are too many tracks", start);
                return;
            }
            file_.tracks.emplace_back();
            read_track(data, offset);
        }
    }

    void read_track(std::span<const std::byte> data, std::size_t offset) {
        ByteReader reader(data);
        std::uint64_t time = 0;
        std::uint8_t running = 0; // The last status, which the next event can leave out.
        bool ended = false;
        while (!ended) {
            const auto position = offset + reader.position();
            const auto delta = read_length(reader);
            auto status = delta ? reader.read_u8() : std::nullopt;
            if (!status) {
                issues_.damaged("A track is cut short", position);
                break;
            }
            time += *delta;
            bool good = false;
            if (*status == meta_event) {
                running = 0;
                good = read_meta(reader, time, ended);
            } else if (*status == system_exclusive || *status == system_exclusive_more) {
                running = 0;
                const auto size = read_length(reader);
                good = size && reader.read_bytes(*size);
            } else if (*status < system_exclusive) {
                std::optional<std::uint8_t> first = status;
                if (*status >= 0x80) {
                    running = *status;
                    first = reader.read_u8();
                }
                good = read_event(reader, time, running, first);
            }
            if (!good) {
                issues_.damaged("A track is damaged, and its rest is left out", position);
                break;
            }
            if (count_ >= MidiLimits::events) {
                issues_.add(IssueKind::unsupported, "The file has too many events", position);
                full_ = true;
                break;
            }
        }
        file_.length = std::max(file_.length, time);
    }

    bool read_event(ByteReader& reader, std::uint64_t time, std::uint8_t status,
                    std::optional<std::uint8_t> first) {
        if (status == 0 || !first || *first > 0x7F) {
            return false;
        }
        MidiEvent event{time, static_cast<std::uint8_t>(status & 0xF0U),
                        static_cast<std::uint8_t>(status & 0x0FU), *first, 0};
        if (event.type != MidiEvent::program_change && event.type != MidiEvent::channel_pressure) {
            const auto second = reader.read_u8();
            if (!second || *second > 0x7F) {
                return false;
            }
            event.second = *second;
        }
        file_.tracks.back().events.push_back(event);
        ++count_;
        return true;
    }

    bool read_meta(ByteReader& reader, std::uint64_t time, bool& ended) {
        const auto type = reader.read_u8();
        const auto size = type ? read_length(reader) : std::nullopt;
        const auto data = size ? reader.read_bytes(*size) : std::nullopt;
        if (!data) {
            return false;
        }
        auto& track = file_.tracks.back();
        if (*type == end_of_track) {
            ended = true;
        } else if (*type == track_name && track.name.empty()) {
            constexpr std::size_t longest = 256;
            for (const auto byte : data->first(std::min(data->size(), longest))) {
                track.name.push_back(std::to_integer<char>(byte));
            }
        } else if (*type == set_tempo && data->size() >= 3 && !fixed_tempo_) {
            if (const auto tempo = big_endian(data->first(3)); tempo != 0) {
                file_.tempos.push_back({time, tempo});
                ++count_;
            }
        } else if (*type == time_signature && data->size() >= 2 && !file_.time_signature) {
            const MidiTimeSignature signature{std::to_integer<std::uint8_t>((*data)[0]),
                                              std::to_integer<std::uint8_t>((*data)[1])};
            if (signature.beats != 0) {
                file_.time_signature = signature;
            }
        }
        return true;
    }

    MidiFile file_;
    IssueList issues_;
    std::size_t count_ = 0; ///< Of events and changes of tempo.
    bool fixed_tempo_ = false;
    bool full_ = false;
};

class MidiWriter {
public:
    std::vector<std::byte> run(const MidiFile& file) {
        const auto tracks = std::max<std::size_t>(file.tracks.size(), 1);
        text("MThd");
        number(6, 4);
        number(1, 2);
        number(static_cast<std::uint32_t>(tracks), 2);
        number(file.ticks_per_quarter, 2);
        for (std::size_t i = 0; i < tracks; ++i) {
            text("MTrk");
            const auto start = bytes_.size();
            number(0, 4);
            write_track(i < file.tracks.size() ? file.tracks[i] : MidiTrack{}, file, i == 0);
            const auto size = static_cast<std::uint32_t>(bytes_.size() - start - 4);
            for (std::size_t byte = 0; byte < 4; ++byte) {
                bytes_[start + byte] = static_cast<std::byte>(size >> (24 - 8 * byte));
            }
        }
        return std::move(bytes_);
    }

private:
    void write_track(const MidiTrack& track, const MidiFile& file, bool first) {
        time_ = 0;
        if (!track.name.empty()) {
            meta(0, track_name, static_cast<std::uint32_t>(track.name.size()));
            text(track.name);
        }
        if (first && file.time_signature) {
            meta(0, time_signature, 4);
            number(file.time_signature->beats, 1);
            number(file.time_signature->unit_power, 1);
            number(24, 1); // MIDI clocks for each click of a metronome.
            number(8, 1);  // 32nds in a quarter.
        }
        auto tempo = first ? file.tempos.begin() : file.tempos.end();
        const auto write_tempos = [&](std::uint64_t until) {
            for (; tempo != file.tempos.end() && tempo->time <= until; ++tempo) {
                meta(tempo->time, set_tempo, 3);
                number(tempo->microseconds, 3);
            }
        };
        for (const auto& event : track.events) {
            write_tempos(event.time);
            advance(event.time);
            number(event.type | event.channel, 1);
            number(event.first, 1);
            if (event.type != MidiEvent::program_change &&
                event.type != MidiEvent::channel_pressure) {
                number(event.second, 1);
            }
        }
        write_tempos(~std::uint64_t{0});
        meta(std::max(file.length, time_), end_of_track, 0);
    }

    void text(std::string_view value) {
        for (const char c : value) {
            bytes_.push_back(static_cast<std::byte>(c));
        }
    }
    void number(std::uint32_t value, unsigned count) {
        while (count-- > 0) {
            bytes_.push_back(static_cast<std::byte>(value >> (8 * count)));
        }
    }
    void length(std::uint32_t value) {
        for (unsigned shift = 21; shift > 0; shift -= 7) {
            if (value >> shift != 0) {
                bytes_.push_back(static_cast<std::byte>((value >> shift & 0x7FU) | 0x80U));
            }
        }
        bytes_.push_back(static_cast<std::byte>(value & 0x7FU));
    }
    void advance(std::uint64_t time) {
        const auto delta = time > time_ ? time - time_ : 0;
        length(static_cast<std::uint32_t>(std::min(delta, MidiLimits::delta)));
        time_ += delta;
    }
    void meta(std::uint64_t time, std::uint8_t type, std::uint32_t size) {
        advance(time);
        number(meta_event, 1);
        number(type, 1);
        length(size);
    }

    std::vector<std::byte> bytes_;
    std::uint64_t time_ = 0;
};

} // namespace

bool is_midi_file(std::span<const std::byte> file) noexcept { return has_id(file, "MThd"); }

ImportResult<MidiFile> read_midi(std::span<const std::byte> file) { return MidiReader().run(file); }

std::vector<std::byte> write_midi(const MidiFile& file) { return MidiWriter().run(file); }

} // namespace tracker::formats
