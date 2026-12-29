#include "formats/mod_reader.h"

#include "formats/byte_reader.h"
#include "formats/sound.h"
#include "formats/xi_parts.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace tracker::formats {

namespace {

constexpr std::size_t name_size = 20;
constexpr std::size_t sample_count = 31;
constexpr std::size_t sample_header_size = 30;
constexpr std::size_t length_at = name_size + sample_count * sample_header_size;
constexpr std::size_t restart_at = length_at + 1;
constexpr std::size_t orders_at = restart_at + 1;
constexpr std::size_t order_places = 128;
constexpr std::size_t mark_at = orders_at + order_places;
constexpr std::size_t patterns_at = mark_at + 4;
constexpr std::uint32_t rows = 64;
constexpr double middle_period = 428; ///< Of the note 49, in which a sample has 8363 Hz.
constexpr int middle_note = 49;

/// Four characters behind the orders tell the number of channels.
std::optional<std::uint32_t> channels_of(std::span<const std::byte> file) {
    if (file.size() < patterns_at) {
        return std::nullopt;
    }
    std::array<char, 4> mark{};
    for (std::size_t i = 0; i < mark.size(); ++i) {
        mark[i] = std::to_integer<char>(file[mark_at + i]);
    }
    const std::string_view text(mark.data(), mark.size());
    for (const std::string_view four : {"M.K.", "M!K!", "M&K!", "N.T.", "FLT4"}) {
        if (text == four) {
            return 4;
        }
    }
    if (text == "CD81" || text == "OKTA" || text == "OCTA") {
        return 8;
    }
    const auto digit = [&](std::size_t place) -> std::optional<std::uint32_t> {
        const char c = mark[place];
        return c >= '0' && c <= '9' ? std::optional(static_cast<std::uint32_t>(c - '0'))
                                    : std::nullopt;
    };
    std::optional<std::uint32_t> channels;
    if (text.substr(1) == "CHN") {
        channels = digit(0);
    } else if (text.substr(0, 3) == "TDZ") {
        channels = digit(3);
    } else if (text.substr(2) == "CH" || text.substr(2) == "CN") {
        const auto tens = digit(0);
        const auto ones = digit(1);
        if (tens && ones) {
            channels = *tens * 10 + *ones;
        }
    }
    return channels && *channels != 0 ? channels : std::nullopt;
}

std::uint32_t byte_at(std::span<const std::byte> bytes, std::size_t place) {
    return std::to_integer<std::uint32_t>(bytes[place]);
}

/// Numbers are big-endian, and count pairs of bytes.
std::uint32_t words_at(std::span<const std::byte> bytes, std::size_t place) {
    return (byte_at(bytes, place) << 8U | byte_at(bytes, place + 1)) * 2;
}

XmCell read_cell(std::span<const std::byte> bytes) {
    XmCell cell;
    const auto period = (byte_at(bytes, 0) & 0x0FU) << 8U | byte_at(bytes, 1);
    if (period != 0) {
        const auto note =
            middle_note + static_cast<int>(std::lround(12.0 * std::log2(middle_period / period)));
        cell.note = static_cast<std::uint8_t>(std::clamp(note, 1, int{XmCell::last_note}));
    }
    cell.instrument =
        static_cast<std::uint8_t>((byte_at(bytes, 0) & 0xF0U) | byte_at(bytes, 2) >> 4U);
    cell.effect = static_cast<std::uint8_t>(byte_at(bytes, 2) & 0x0FU);
    cell.parameter = static_cast<std::uint8_t>(byte_at(bytes, 3));
    return cell;
}

struct Header {
    std::size_t size = 0;
    XiInstrument instrument; ///< With one sample.
};

Header read_header(std::span<const std::byte> bytes) {
    Header header;
    header.size = words_at(bytes, 22);
    auto& sample = header.instrument.samples.emplace_back();
    header.instrument.name = read_xi_name(bytes.first(xi_name_size));
    sample.name = header.instrument.name;
    // Four bits with a sign, in eighths of a semitone.
    const auto finetune = static_cast<int>(byte_at(bytes, 24) & 0x0FU);
    sample.finetune = static_cast<std::int8_t>((finetune >= 8 ? finetune - 16 : finetune) * 16);
    sample.volume = static_cast<std::uint8_t>(std::min(byte_at(bytes, 25), 64U));
    sample.bits = 8;
    sample.loop_start = words_at(bytes, 26);
    sample.loop_length = words_at(bytes, 28);
    sample.looped = sample.loop_length > 2; // A pair of bytes stands for no loop.
    return header;
}

} // namespace

bool is_mod(std::span<const std::byte> file) { return channels_of(file).has_value(); }

ImportResult<XmSong> read_mod(std::span<const std::byte> file) {
    const auto channels = channels_of(file);
    if (!channels) {
        return {std::nullopt, "this isn't a MOD song with 31 samples", {}};
    }
    IssueList issues;
    XmSong song;
    song.from_mod = true;
    song.channels = *channels;
    song.name = read_xi_name(file.first(name_size));
    song.restart = byte_at(file, restart_at);
    std::vector<std::size_t> sizes;
    for (std::size_t i = 0; i < sample_count; ++i) {
        auto header =
            read_header(file.subspan(name_size + i * sample_header_size, sample_header_size));
        sizes.push_back(header.size);
        song.instruments.push_back(std::move(header.instrument));
    }
    // Patterns behind the end of the song are stored too, if one of the places names them.
    std::uint32_t last = 0;
    const auto length = std::min<std::size_t>(byte_at(file, length_at), order_places);
    for (std::size_t i = 0; i < order_places; ++i) {
        const auto pattern = byte_at(file, orders_at + i);
        last = std::max(last, pattern);
        if (i < length) {
            song.orders.push_back(static_cast<std::uint8_t>(pattern));
        }
    }

    ByteReader reader(file.subspan(patterns_at));
    bool complete = true;
    const std::size_t row_size = std::size_t{song.channels} * 4;
    for (std::uint32_t i = 0; i <= last && complete; ++i) {
        auto& pattern = song.patterns.emplace_back();
        pattern.rows = rows;
        for (std::uint32_t row = 0; row < rows && complete; ++row) {
            const auto bytes = reader.read_bytes(row_size);
            complete = bytes.has_value();
            for (std::size_t c = 0; complete && c < song.channels; ++c) {
                pattern.cells.push_back(read_cell(bytes->subspan(c * 4, 4)));
            }
        }
    }
    for (std::size_t i = 0; i < sample_count && complete; ++i) {
        const auto bytes = *reader.read_bytes(std::min(sizes[i], reader.remaining()));
        complete = bytes.size() == sizes[i];
        song.instruments[i].samples[0].values = decode_sound(bytes, {.bytes = 1}, 1);
    }
    if (!complete) {
        issues.damaged("The file ends too early", file.size());
    }
    return {std::move(song), {}, issues.take()};
}

} // namespace tracker::formats
