#include "formats/xm_reader.h"

#include "formats/byte_reader.h"
#include "formats/sound.h"
#include "formats/xi_parts.h"

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>

namespace tracker::formats {

namespace {

constexpr std::string_view signature = "Extended Module: ";
constexpr std::size_t start_size = 60;      ///< Up to the header, whose size is a field.
constexpr std::size_t smallest_header = 16; ///< Without its size and the orders.
constexpr std::size_t order_places = 256;
constexpr std::uint16_t known_version = 0x0104;
constexpr std::uint8_t adpcm_mark = 0xAD; ///< Samples that ModPlug Tracker has packed.
constexpr std::size_t adpcm_table = 16;

class XmReader {
public:
    explicit XmReader(std::span<const std::byte> file) : file_(file), reader_(file) {}

    ImportResult<XmSong> run() {
        if (!is_xm(file_)) {
            return {std::nullopt, "this isn't an XM song", {}};
        }
        const auto start = reader_.read_bytes(start_size);
        if (!start) {
            return {std::nullopt, "the XM song ends too early", {}};
        }
        XiFields fields(start->subspan(signature.size()));
        song_.name = fields.name(20);
        static_cast<void>(fields.u8());     // The end of the text.
        static_cast<void>(fields.name(20)); // The program that wrote it.
        if (fields.u16() != known_version) {
            return {std::nullopt, "only version 1.04 of XM songs can be read", {}};
        }
        const auto header = read_block();
        if (!header || header->size() < smallest_header) {
            return {std::nullopt, "the XM song ends too early", {}};
        }
        XiFields settings(*header);
        const std::size_t length = settings.u16();
        song_.restart = settings.u16();
        song_.channels = settings.u16();
        const std::size_t patterns = settings.u16();
        const std::size_t instruments = settings.u16();
        song_.linear_slides = (settings.u16() & 1U) != 0;
        song_.speed = settings.u16();
        song_.bpm = settings.u16();
        if (song_.channels == 0 || song_.channels > max_xm_channels) {
            return {std::nullopt, "the XM song has an impossible number of channels", {}};
        }
        for (std::size_t i = 0; i < std::min(length, order_places); ++i) {
            song_.orders.push_back(settings.u8());
        }
        // Both can be cut short, and a wrong number would only lead to more of the same.
        for (std::size_t i = 0; i < std::min<std::size_t>(patterns, 256); ++i) {
            if (!read_pattern()) {
                return ends_early();
            }
        }
        for (std::size_t i = 0; i < std::min<std::size_t>(instruments, 255); ++i) {
            if (!read_instrument()) {
                return ends_early();
            }
        }
        return {std::move(song_), {}, issues_.take()};
    }

private:
    ImportResult<XmSong> ends_early() {
        issues_.damaged("The file ends too early", file_.size());
        return {std::move(song_), {}, issues_.take()};
    }

    /// What follows a size that counts itself. If the file ends in it, what is there.
    std::optional<std::span<const std::byte>> read_block(std::size_t smallest = 4) {
        const auto size = reader_.read_u32();
        if (!size) {
            return std::nullopt;
        }
        return reader_.read_bytes(
            std::min(std::max<std::size_t>(*size, smallest) - 4, reader_.remaining()));
    }

    bool read_pattern() {
        const auto header = read_block(9);
        if (!header || header->size() < 5) {
            return false;
        }
        XiFields fields(*header);
        static_cast<void>(fields.u8()); // The kind of packing, of which there is one.
        auto& pattern = song_.patterns.emplace_back();
        pattern.rows = fields.u16();
        const std::size_t size = fields.u16();
        if (pattern.rows == 0 || pattern.rows > max_xm_rows) {
            issues_.damaged("A pattern has an impossible length", reader_.position());
            pattern.rows = std::clamp(pattern.rows, 1U, max_xm_rows);
        }
        const auto packed = *reader_.read_bytes(std::min(size, reader_.remaining()));
        ByteReader cells(packed);
        // Every cell takes a byte at least, so a small file can't make a large pattern.
        while (cells.remaining() != 0 &&
               pattern.cells.size() < std::size_t{pattern.rows} * song_.channels) {
            pattern.cells.push_back(read_cell(cells));
        }
        return packed.size() == size;
    }

    static XmCell read_cell(ByteReader& bytes) {
        const auto next = [&] { return bytes.read_u8().value_or(0); };
        const std::uint8_t first = next();
        XmCell cell;
        if ((first & 0x80U) == 0) { // All fields follow.
            cell.note = first;
            cell.instrument = next();
            cell.volume = next();
            cell.effect = next();
            cell.parameter = next();
            return cell;
        }
        std::uint32_t bit = 1;
        for (auto* const field :
             {&cell.note, &cell.instrument, &cell.volume, &cell.effect, &cell.parameter}) {
            if ((first & bit) != 0) {
                *field = next();
            }
            bit *= 2;
        }
        return cell;
    }

    bool read_instrument() {
        constexpr std::size_t shortest = 29; // Up to the number of samples.
        const auto header = read_block(shortest);
        if (!header || header->size() < shortest - 4) {
            return false;
        }
        XiFields fields(*header);
        auto& instrument = song_.instruments.emplace_back();
        instrument.name = fields.name();
        static_cast<void>(fields.u8()); // The type, which programs leave at any value.
        const std::size_t count = fields.u16();
        if (count == 0) {
            return true;
        }
        if (count > max_xi_samples) {
            issues_.damaged("An instrument has too many samples", reader_.position());
            return false; // Nothing behind it can be found.
        }
        static_cast<void>(fields.u32()); // The size of the headers of samples: always the same.
        read_xi_settings(fields, instrument);
        std::vector<XiSampleLayout> layouts;
        for (std::size_t i = 0; i < count; ++i) {
            const auto sample = reader_.read_bytes(xi_sample_header_size);
            if (!sample) {
                return false;
            }
            auto& layout = layouts.emplace_back(
                read_xi_sample_header(*sample, false, instrument.samples.emplace_back()));
            if (layout.reserved == adpcm_mark && instrument.samples.back().bits == 8) {
                issues_.add(IssueKind::unsupported, "Samples packed with ADPCM are left out",
                            reader_.position());
                layout.known = false;
                layout.size =
                    static_cast<std::uint32_t>(adpcm_table + layout.size / 2 + layout.size % 2);
            }
        }
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t size = layouts[i].size;
            const auto bytes = *reader_.read_bytes(std::min(size, reader_.remaining()));
            if (layouts[i].known) {
                read_xi_values(instrument.samples[i], layouts[i], bytes);
            }
            if (bytes.size() < size) {
                return false;
            }
        }
        return true;
    }

    std::span<const std::byte> file_;
    ByteReader reader_;
    IssueList issues_;
    XmSong song_;
};

} // namespace

bool is_xm(std::span<const std::byte> file) {
    return file.size() >= signature.size() && is_chunk_id(file.first(signature.size()), signature);
}

ImportResult<XmSong> read_xm(std::span<const std::byte> file) { return XmReader(file).run(); }

} // namespace tracker::formats
