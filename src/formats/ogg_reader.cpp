#include "formats/ogg_reader.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <complex>
#include <cstdint>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Written from the Vorbis I specification and RFC 3533, which describes OGG.
namespace tracker::formats {

namespace {

/// A few bytes can stand for a whole block of silence, so the size of the file is no limit.
constexpr std::size_t max_values = std::size_t{1} << 28;
/// Of all codebooks together. Those of real files have some thousand.
constexpr std::size_t max_entries = std::size_t{1} << 20;
constexpr std::uint32_t max_dimensions = 4096;

// Pages and packets.

std::uint64_t read_number(std::span<const std::byte> bytes) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        value |= std::to_integer<std::uint64_t>(bytes[i]) << (8 * i);
    }
    return value;
}

struct Page {
    bool continues = false; ///< Its first packet began on the page before.
    bool last = false;
    std::int64_t position = -1; ///< Of its end, in frames, or -1 if no packet ends here.
    std::uint32_t stream = 0;
    std::span<const std::byte> sizes; ///< Of the parts of packets. One below 255 ends a packet.
    std::span<const std::byte> data;
};

enum class PageStatus : std::uint8_t {
    good,
    ended,   ///< The file ends in the middle.
    unknown, ///< No page begins here.
    damaged,
};

[[maybe_unused]] std::uint32_t page_checksum(std::span<const std::byte> page) {
    static constexpr auto table = [] {
        std::array<std::uint32_t, 256> values{};
        for (std::uint32_t i = 0; i < values.size(); ++i) {
            values[i] = i << 24;
            for (int bit = 0; bit < 8; ++bit) {
                values[i] = values[i] << 1 ^ (values[i] >> 31 != 0 ? 0x04C11DB7U : 0U);
            }
        }
        return values;
    }();
    constexpr std::size_t checksum_at = 22;
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < page.size(); ++i) {
        // The checksum itself counts as zeros.
        const bool own = i >= checksum_at && i < checksum_at + 4;
        const auto byte = own ? 0U : std::to_integer<std::uint32_t>(page[i]);
        value = value << 8 ^ table[value >> 24 ^ byte];
    }
    return value;
}

/// Takes the next page from the beginning of `rest`. The checksum takes most of the time.
PageStatus next_page(std::span<const std::byte>& rest, Page& page,
                     [[maybe_unused]] bool checked = true) {
    constexpr std::size_t header_size = 27;
    if (rest.size() < header_size) {
        return PageStatus::ended;
    }
    if (!is_chunk_id(rest.first(4), "OggS") || rest[4] != std::byte{0}) {
        return PageStatus::unknown;
    }
    const auto flags = std::to_integer<std::uint32_t>(rest[5]);
    const auto count = std::to_integer<std::size_t>(rest[26]);
    if (rest.size() - header_size < count) {
        return PageStatus::ended;
    }
    page.continues = (flags & 1) != 0;
    page.last = (flags & 4) != 0;
    page.position = static_cast<std::int64_t>(read_number(rest.subspan(6, 8)));
    page.stream = static_cast<std::uint32_t>(read_number(rest.subspan(14, 4)));
    page.sizes = rest.subspan(header_size, count);
    std::size_t size = 0;
    for (const auto part : page.sizes) {
        size += std::to_integer<std::size_t>(part);
    }
    const auto start = header_size + count;
    if (rest.size() - start < size) {
        return PageStatus::ended;
    }
#ifndef FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION
    // Otherwise nearly every change by the fuzzer would end here.
    if (checked && page_checksum(rest.first(start + size)) != read_number(rest.subspan(22, 4))) {
        return PageStatus::damaged;
    }
#endif
    page.data = rest.subspan(start, size);
    rest = rest.subspan(start + size);
    return PageStatus::good;
}

/// Takes bits from the lowest one up. Past the end it returns zeros and sets failed().
class BitReader {
public:
    explicit BitReader(std::span<const std::byte> data) noexcept : data_(data) {}

    /// Up to 32 bits.
    std::uint32_t bits(std::uint32_t count) noexcept {
        const auto value = peek();
        skip(count);
        return failed_ ? 0 : static_cast<std::uint32_t>(value & ((std::uint64_t{1} << count) - 1));
    }
    bool flag() noexcept { return bits(1) != 0; }

    /// The next 32 bits. Those past the end are 0.
    [[nodiscard]] std::uint32_t peek() const noexcept {
        std::uint64_t value = 0;
        const std::size_t first = position_ / 8;
        for (std::size_t i = 0; i < 5 && first + i < data_.size(); ++i) {
            value |= std::to_integer<std::uint64_t>(data_[first + i]) << (8 * i);
        }
        return static_cast<std::uint32_t>(value >> (position_ % 8));
    }
    void skip(std::size_t count) noexcept {
        if (count > left()) {
            failed_ = true;
            position_ = data_.size() * 8;
        } else {
            position_ += count;
        }
    }
    [[nodiscard]] std::size_t left() const noexcept { return data_.size() * 8 - position_; }
    [[nodiscard]] bool failed() const noexcept { return failed_; }

private:
    std::span<const std::byte> data_;
    std::size_t position_ = 0; ///< In bits.
    bool failed_ = false;
};

constexpr std::uint32_t reversed(std::uint32_t value) {
    value = (value >> 1 & 0x55555555U) | (value & 0x55555555U) << 1;
    value = (value >> 2 & 0x33333333U) | (value & 0x33333333U) << 2;
    value = (value >> 4 & 0x0F0F0F0FU) | (value & 0x0F0F0F0FU) << 4;
    value = (value >> 8 & 0x00FF00FFU) | (value & 0x00FF00FFU) << 8;
    return value >> 16 | value << 16;
}

constexpr std::uint32_t width_of(std::uint32_t value) {
    return static_cast<std::uint32_t>(std::bit_width(value));
}

// The headers.

/// A code for numbers, each of which can stand for a vector.
class Codebook {
public:
    /// Adds the number of its entries to `entries`.
    bool read(BitReader& reader, std::size_t& entries) {
        if (reader.bits(24) != 0x564342) {
            return false;
        }
        dimensions = reader.bits(16);
        const std::uint32_t count = reader.bits(24);
        entries += count;
        if (reader.failed() || dimensions == 0 || dimensions > max_dimensions || count == 0 ||
            entries > max_entries) {
            return false;
        }
        std::vector<std::uint8_t> lengths(count); // 0 for an entry that isn't used.
        if (reader.flag()) {
            // Entries in the order of their lengths.
            std::uint32_t length = reader.bits(5) + 1;
            for (std::uint32_t first = 0; first < count; ++length) {
                const auto same = reader.bits(width_of(count - first));
                if (reader.failed() || same > count - first || length > 32) {
                    return false;
                }
                std::fill_n(lengths.begin() + first, same, static_cast<std::uint8_t>(length));
                first += same;
            }
        } else {
            const bool sparse = reader.flag();
            for (auto& length : lengths) {
                if (!sparse || reader.flag()) {
                    length = static_cast<std::uint8_t>(reader.bits(5) + 1);
                }
                if (reader.failed()) {
                    return false;
                }
            }
        }
        return assign_codes(lengths) && read_vectors(reader, count);
    }

    /// The number of an entry, or nothing if the packet ends.
    [[nodiscard]] std::optional<std::uint32_t> decode(BitReader& reader) const {
        if (codes_.empty()) {
            return std::nullopt;
        }
        // The codes fill the whole range, so the last one that isn't larger must be the right one.
        const auto next = reversed(reader.peek());
        const auto after = std::ranges::upper_bound(codes_, next, {}, &Code::bits);
        const auto& code = *(after - 1); // The first one is 0.
        reader.skip(code.length);
        if (reader.failed()) {
            return std::nullopt;
        }
        return code.entry;
    }

    [[nodiscard]] bool has_vectors() const noexcept { return !factors_.empty(); }

    /// Calls `use` with each number of an entry's vector and its place, until it returns false.
    template <typename Use> void vector(std::uint32_t entry, Use use) const {
        float last = 0.0F;
        std::uint32_t rest = entry;
        for (std::uint32_t i = 0; i < dimensions; ++i) {
            std::size_t place = 0;
            if (each_place_) {
                place = rest % factors_.size();
                rest /= static_cast<std::uint32_t>(factors_.size());
            } else {
                place = std::size_t{entry} * dimensions + i;
            }
            const float value = factors_[place] + last;
            if (add_up_) {
                last = value;
            }
            if (!use(i, value)) {
                return;
            }
        }
    }

    std::uint32_t dimensions = 0;

private:
    struct Code {
        std::uint32_t bits = 0; ///< The first bit of the file is the highest one.
        std::uint32_t entry = 0;
        std::uint8_t length = 0;
    };

    /// Each entry gets the lowest code that is still free. False if the codes don't fit, or leave a
    /// gap.
    bool assign_codes(const std::vector<std::uint8_t>& lengths) {
        std::array<std::uint32_t, 33> free{}; // One free branch for each length, or 0.
        std::size_t used = 0;
        for (std::uint32_t entry = 0; entry < lengths.size(); ++entry) {
            const std::uint32_t length = lengths[entry];
            if (length == 0) {
                continue;
            }
            std::uint32_t code = 0;
            std::uint32_t branch = length;
            if (used++ == 0) {
                branch = 0;
            } else {
                while (branch > 0 && free[branch] == 0) {
                    --branch;
                }
                if (branch == 0) {
                    return false;
                }
                code = std::exchange(free[branch], 0);
            }
            for (std::uint32_t i = branch + 1; i <= length; ++i) {
                free[i] = code + (1U << (32 - i));
            }
            codes_.push_back({code, entry, static_cast<std::uint8_t>(length)});
        }
        std::ranges::sort(codes_, {}, &Code::bits);
        // A single entry needs no code, but has one.
        return used <= 1 || std::ranges::all_of(free, [](auto branch) { return branch == 0; });
    }

    static float read_float(BitReader& reader) {
        const auto bits = reader.bits(32);
        const auto mantissa = static_cast<double>(bits & 0x1FFFFF);
        const auto exponent = static_cast<int>(bits >> 21 & 0x3FF) - 788;
        const double value = std::ldexp((bits >> 31) != 0 ? -mantissa : mantissa, exponent);
        // Far beyond any sound, and far from overflowing in what follows.
        return static_cast<float>(std::clamp(value, -1e12, 1e12));
    }

    bool read_vectors(BitReader& reader, std::uint32_t count) {
        const auto type = reader.bits(4);
        if (type == 0) {
            return !reader.failed();
        }
        if (type > 2) {
            return false;
        }
        const float lowest = read_float(reader);
        const float step = read_float(reader);
        const std::uint32_t width = reader.bits(4) + 1;
        add_up_ = reader.flag();
        each_place_ = type == 1;
        std::size_t size = std::size_t{count} * dimensions;
        if (each_place_) {
            // The largest number of values for each place that gives no more vectors than entries.
            const auto fits = [&](std::size_t values) {
                std::size_t vectors = 1;
                for (std::uint32_t i = 0; i < dimensions && vectors <= count; ++i) {
                    vectors *= values;
                    if (values == 1) {
                        break;
                    }
                }
                return vectors <= count;
            };
            size = static_cast<std::size_t>(std::pow(count, 1.0 / dimensions));
            size = std::max<std::size_t>(size, 1);
            while (!fits(size)) {
                --size;
            }
            while (fits(size + 1)) {
                ++size;
            }
        }
        if (reader.failed() || size > reader.left() / width) {
            return false;
        }
        factors_.reserve(size);
        for (std::size_t i = 0; i < size; ++i) {
            factors_.push_back(static_cast<float>(reader.bits(width)) * step + lowest);
        }
        return true;
    }

    std::vector<Code> codes_; ///< In order.
    std::vector<float> factors_;
    bool each_place_ = false; ///< The vectors are all combinations of the factors.
    bool add_up_ = false;     ///< Each value of a vector is added to the one before.
};

/// The rough shape of a spectrum: lines between some points.
struct Floor {
    struct Class {
        std::uint32_t dimensions = 0;
        std::uint32_t subclass_bits = 0;
        std::uint32_t main_book = 0;
        std::array<std::optional<std::uint32_t>, 8> books;
    };
    struct Neighbours {
        std::uint8_t low = 0;
        std::uint8_t high = 0;
    };

    bool read(BitReader& reader, std::size_t book_count) {
        parts.resize(reader.bits(5));
        std::uint32_t class_count = 0;
        for (auto& part : parts) {
            part = static_cast<std::uint8_t>(reader.bits(4));
            class_count = std::max(class_count, part + 1U);
        }
        for (auto& type : std::span(classes).first(class_count)) {
            type.dimensions = reader.bits(3) + 1;
            type.subclass_bits = reader.bits(2);
            if (type.subclass_bits > 0) {
                type.main_book = reader.bits(8);
                if (type.main_book >= book_count) {
                    return false;
                }
            }
            for (auto& book : std::span(type.books).first(std::size_t{1} << type.subclass_bits)) {
                const auto number = reader.bits(8);
                if (number > book_count) {
                    return false;
                }
                if (number > 0) {
                    book = number - 1;
                }
            }
        }
        factor = reader.bits(2) + 1;
        const auto width = reader.bits(4);
        places = {0, 1U << width};
        for (const auto part : parts) {
            for (std::uint32_t i = 0; i < classes[part].dimensions; ++i) {
                places.push_back(reader.bits(width));
            }
        }
        constexpr std::size_t max_points = 65;
        if (reader.failed() || places.size() > max_points) {
            return false;
        }
        order.resize(places.size());
        for (std::size_t i = 0; i < order.size(); ++i) {
            order[i] = static_cast<std::uint8_t>(i);
        }
        std::ranges::sort(order, {}, [&](std::uint8_t point) { return places[point]; });
        for (std::size_t i = 1; i < order.size(); ++i) {
            if (places[order[i - 1]] == places[order[i]]) {
                return false;
            }
        }
        // The nearest points on both sides, among those that come earlier in the file.
        neighbours.resize(places.size());
        for (std::size_t i = 2; i < places.size(); ++i) {
            Neighbours near{0, 1};
            for (std::size_t j = 2; j < i; ++j) {
                if (places[j] < places[i] && places[j] > places[near.low]) {
                    near.low = static_cast<std::uint8_t>(j);
                }
                if (places[j] > places[i] && places[j] < places[near.high]) {
                    near.high = static_cast<std::uint8_t>(j);
                }
            }
            neighbours[i] = near;
        }
        return true;
    }

    std::vector<std::uint8_t> parts; ///< The class of each group of points.
    std::array<Class, 16> classes;
    std::uint32_t factor = 1;
    std::vector<std::uint32_t> places;
    std::vector<std::uint8_t> order; ///< The points from left to right.
    std::vector<Neighbours> neighbours;
};

/// How the fine shape of a spectrum is stored.
struct Residue {
    bool read(BitReader& reader, const std::vector<Codebook>& all_books) {
        type = reader.bits(16);
        begin = reader.bits(24);
        end = reader.bits(24);
        part_size = reader.bits(24) + 1;
        classes.resize(reader.bits(6) + 1);
        class_book = reader.bits(8);
        if (reader.failed() || type > 2 || class_book >= all_books.size()) {
            return false;
        }
        std::vector<std::uint32_t> used(classes.size());
        for (auto& passes : used) {
            passes = reader.bits(3);
            if (reader.flag()) {
                passes |= reader.bits(5) << 3;
            }
        }
        for (std::size_t i = 0; i < classes.size(); ++i) {
            for (std::size_t pass = 0; pass < pass_count; ++pass) {
                if ((used[i] >> pass & 1) != 0) {
                    const auto book = reader.bits(8);
                    if (book >= all_books.size() || !all_books[book].has_vectors()) {
                        return false;
                    }
                    classes[i][pass] = book;
                }
            }
        }
        return !reader.failed();
    }

    static constexpr std::size_t pass_count = 8;
    std::uint32_t type = 0;
    std::uint32_t begin = 0;
    std::uint32_t end = 0;
    std::uint32_t part_size = 1;
    std::uint32_t class_book = 0;
    std::vector<std::array<std::optional<std::uint32_t>, pass_count>> classes;
};

struct Mapping {
    struct Coupling {
        std::uint32_t magnitude = 0;
        std::uint32_t angle = 0;
    };
    struct Group {
        std::uint32_t floor = 0;
        std::uint32_t residue = 0;
    };

    bool read(BitReader& reader, std::uint32_t channels, std::size_t floor_count,
              std::size_t residue_count) {
        if (reader.bits(16) != 0) {
            return false;
        }
        groups.resize(reader.flag() ? reader.bits(4) + 1 : 1);
        if (reader.flag()) {
            couplings.resize(reader.bits(8) + 1);
            const auto width = width_of(channels - 1);
            for (auto& coupling : couplings) {
                coupling.magnitude = reader.bits(width);
                coupling.angle = reader.bits(width);
                if (coupling.magnitude == coupling.angle || coupling.magnitude >= channels ||
                    coupling.angle >= channels) {
                    return false;
                }
            }
        }
        if (reader.bits(2) != 0) {
            return false;
        }
        group_of_channel.resize(channels);
        if (groups.size() > 1) {
            for (auto& group : group_of_channel) {
                group = reader.bits(4);
                if (group >= groups.size()) {
                    return false;
                }
            }
        }
        for (auto& group : groups) {
            static_cast<void>(reader.bits(8));
            group.floor = reader.bits(8);
            group.residue = reader.bits(8);
            if (group.floor >= floor_count || group.residue >= residue_count) {
                return false;
            }
        }
        return !reader.failed();
    }

    std::vector<Coupling> couplings;
    std::vector<Group> groups;
    std::vector<std::uint32_t> group_of_channel;
};

struct Mode {
    bool long_block = false;
    std::uint32_t mapping = 0;
};

struct Setup {
    std::uint32_t channels = 0;
    std::uint32_t sample_rate = 0;
    std::array<std::size_t, 2> block_sizes{}; ///< Of short and long blocks.
    std::vector<Codebook> books;
    std::vector<Floor> floors;
    std::vector<Residue> residues;
    std::vector<Mapping> mappings;
    std::vector<Mode> modes;
};

/// After the seven bytes that every header begins with.
constexpr std::size_t header_start = 7;

bool is_header(std::span<const std::byte> packet, std::uint8_t type) {
    return packet.size() >= header_start && packet[0] == std::byte{type} &&
           is_chunk_id(packet.subspan(1, header_start - 1), "vorbis");
}

/// These return a problem, or nothing.
std::string read_identification(std::span<const std::byte> packet, Setup& setup) {
    BitReader reader(packet.subspan(header_start));
    const auto version = reader.bits(32);
    setup.channels = reader.bits(8);
    setup.sample_rate = reader.bits(32);
    reader.skip(96); // Bit rates.
    const auto short_bits = reader.bits(4);
    const auto long_bits = reader.bits(4);
    const bool complete = reader.flag();
    if (!complete || short_bits < 6 || long_bits > 13 || short_bits > long_bits) {
        return "the OGG file is damaged";
    }
    if (version != 0 || setup.channels == 0 || setup.channels > max_sound_channels ||
        setup.sample_rate == 0 || setup.sample_rate > max_sound_rate) {
        return "the OGG file has a format that isn't supported";
    }
    setup.block_sizes = {std::size_t{1} << short_bits, std::size_t{1} << long_bits};
    return {};
}

std::string read_setup(std::span<const std::byte> packet, Setup& setup) {
    const std::string damaged = "the OGG file is damaged";
    BitReader reader(packet.subspan(header_start));
    setup.books.resize(reader.bits(8) + 1);
    std::size_t entries = 0;
    for (auto& book : setup.books) {
        if (!book.read(reader, entries)) {
            return damaged;
        }
    }
    for (auto left = reader.bits(6) + 1; left > 0; --left) {
        if (reader.bits(16) != 0) { // Reserved for transforms that don't exist.
            return damaged;
        }
    }
    setup.floors.resize(reader.bits(6) + 1);
    for (auto& floor : setup.floors) {
        const auto type = reader.bits(16);
        if (type == 0 && !reader.failed()) {
            // Only encoders from before the first release use it.
            return "the OGG file has a format that isn't supported";
        }
        if (type != 1 || !floor.read(reader, setup.books.size())) {
            return damaged;
        }
    }
    setup.residues.resize(reader.bits(6) + 1);
    for (auto& residue : setup.residues) {
        if (!residue.read(reader, setup.books)) {
            return damaged;
        }
    }
    setup.mappings.resize(reader.bits(6) + 1);
    for (auto& mapping : setup.mappings) {
        if (!mapping.read(reader, setup.channels, setup.floors.size(), setup.residues.size())) {
            return damaged;
        }
    }
    setup.modes.resize(reader.bits(6) + 1);
    for (auto& mode : setup.modes) {
        mode.long_block = reader.flag();
        const auto types = reader.bits(32); // Of window and transform; there is one of each.
        mode.mapping = reader.bits(8);
        if (types != 0 || mode.mapping >= setup.mappings.size()) {
            return damaged;
        }
    }
    return reader.flag() ? std::string() : damaged;
}

// The sound.

/// Turns a spectrum into a block that is twice as long.
class Transform {
public:
    using Complex = std::complex<float>;

    /// `size` is that of the spectrum, a power of two from 32 on.
    explicit Transform(std::size_t size)
        : size_(size), values_(size / 2), twist_(size / 2), roots_(size / 4), half_(size) {
        const auto turn = [](double part) {
            const double angle = -2.0 * std::numbers::pi * part;
            return Complex(static_cast<float>(std::cos(angle)),
                           static_cast<float>(std::sin(angle)));
        };
        const auto points = static_cast<double>(size / 2);
        for (std::size_t i = 0; i < twist_.size(); ++i) {
            twist_[i] = turn((static_cast<double>(i) + 0.125) / (4.0 * points));
        }
        for (std::size_t i = 0; i < roots_.size(); ++i) {
            roots_[i] = turn(static_cast<double>(i) / points);
        }
    }

    /// Value i of the block is the sum of spectrum[k] * cos(pi / size * (i + 1/2 + size/2) *
    /// (k + 1/2)).
    void run(std::span<const float> spectrum, std::span<float> block) {
        // A cosine transform of type IV, by a Fourier transform of half its size.
        const std::size_t points = size_ / 2;
        for (std::size_t i = 0; i < points; ++i) {
            values_[i] = times({spectrum[2 * i], spectrum[size_ - 1 - 2 * i]}, twist_[i]);
        }
        fourier();
        for (std::size_t i = 0; i < points; ++i) {
            const auto value = times(values_[i], twist_[i]);
            half_[2 * i] = value.real();
            half_[size_ - 1 - 2 * i] = -value.imag();
        }
        // The rest of the block mirrors it.
        for (std::size_t i = 0; i < points; ++i) {
            block[i] = half_[i + points];
            block[size_ + points + i] = -half_[i];
        }
        for (std::size_t i = 0; i < size_; ++i) {
            block[points + i] = -half_[size_ - 1 - i];
        }
    }

private:
    /// Without the checks for infinite values that the standard operator makes.
    static Complex times(Complex a, Complex b) {
        return {a.real() * b.real() - a.imag() * b.imag(),
                a.real() * b.imag() + a.imag() * b.real()};
    }

    void fourier() {
        const std::size_t points = values_.size();
        for (std::size_t i = 1, j = 0; i < points; ++i) {
            std::size_t bit = points / 2;
            for (; (j & bit) != 0; bit /= 2) {
                j ^= bit;
            }
            j ^= bit;
            if (i < j) {
                std::swap(values_[i], values_[j]);
            }
        }
        for (std::size_t half = 1; half < points; half *= 2) {
            const std::size_t step = points / (2 * half);
            for (std::size_t first = 0; first < points; first += 2 * half) {
                for (std::size_t i = 0; i < half; ++i) {
                    const auto a = values_[first + i];
                    const auto b = times(values_[first + i + half], roots_[i * step]);
                    values_[first + i] = a + b;
                    values_[first + i + half] = a - b;
                }
            }
        }
    }

    std::size_t size_;
    std::vector<Complex> values_;
    std::vector<Complex> twist_;
    std::vector<Complex> roots_;
    std::vector<float> half_;
};

/// The levels of floors: 256 steps of 35/64 dB, of which the last one is 1.
const std::array<float, 256>& floor_levels() {
    static const auto levels = [] {
        std::array<float, 256> values{};
        for (std::size_t i = 0; i < values.size(); ++i) {
            const double decibels = (static_cast<double>(i) - 255.0) * 140.0 / 256.0;
            values[i] = static_cast<float>(std::pow(10.0, decibels / 20.0));
        }
        return values;
    }();
    return levels;
}

class Decoder {
public:
    explicit Decoder(const Setup& setup)
        : setup_(setup),
          transforms_{Transform(setup.block_sizes[0] / 2), Transform(setup.block_sizes[1] / 2)},
          levels_(setup.channels), spectra_(setup.channels), block_(setup.block_sizes[1]) {
        for (std::size_t i = 0; i < slopes_.size(); ++i) {
            slopes_[i].resize(setup.block_sizes[i] / 2);
            for (std::size_t j = 0; j < slopes_[i].size(); ++j) {
                const double place =
                    (static_cast<double>(j) + 0.5) / static_cast<double>(slopes_[i].size());
                const double sine = std::sin(place * std::numbers::pi / 2);
                slopes_[i][j] = static_cast<float>(std::sin(std::numbers::pi / 2 * sine * sine));
            }
        }
        // The order of the channels is fixed up to eight of them. The centre comes second in these.
        const auto count = setup.channels;
        kept_ = {0, count == 3 || (count >= 5 && count <= 8) ? 2U : 1U};
        kept_count_ = std::min(count, 2U);
    }

    [[nodiscard]] std::size_t channels() const noexcept { return kept_count_; }

    /// Appends the frames that a packet completes, interleaved. Leaves out what is no sound.
    void decode(std::span<const std::byte> packet, std::vector<float>& sound) {
        BitReader reader(packet);
        if (reader.flag()) {
            return;
        }
        const auto number =
            reader.bits(width_of(static_cast<std::uint32_t>(setup_.modes.size() - 1)));
        if (reader.failed() || number >= setup_.modes.size()) {
            return;
        }
        const auto& mode = setup_.modes[number];
        // A long block has the slope of a short one beside a short one.
        const bool long_before = mode.long_block && reader.flag();
        const bool long_after = mode.long_block && reader.flag();
        const std::size_t size = setup_.block_sizes[mode.long_block ? 1 : 0];
        read_spectra(reader, setup_.mappings[mode.mapping], size / 2);

        const std::size_t frames = last_size_ == 0 ? 0 : last_size_ / 4 + size / 4;
        const std::size_t old_end = sound.size();
        sound.resize(old_end + frames * kept_count_);
        for (std::size_t i = 0; i < kept_count_; ++i) {
            const auto block = std::span(block_).first(size);
            transforms_[mode.long_block ? 1 : 0].run(std::span(spectra_[kept_[i]]).first(size / 2),
                                                     block);
            apply_slope(block.first(size / 2), slopes_[long_before ? 1 : 0], false);
            apply_slope(block.last(size / 2), slopes_[long_after ? 1 : 0], true);
            // The middles of the slopes lie at the same time.
            auto& tail = tails_[i];
            for (std::size_t frame = 0; frame < frames; ++frame) {
                float value = frame < tail.size() ? tail[frame] : 0.0F;
                if (frame + size / 4 >= last_size_ / 4) {
                    value += block[frame + size / 4 - last_size_ / 4];
                }
                constexpr float limit = 65536.0F;
                sound[old_end + frame * kept_count_ + i] =
                    std::isfinite(value) ? std::clamp(value, -limit, limit) : 0.0F;
            }
            tail.assign(block.begin() + static_cast<std::ptrdiff_t>(size / 2), block.end());
        }
        last_size_ = size;
    }

private:
    /// Fades half a block in, or out if `falling` is set. The slope is in the middle of the half,
    /// between silence and full level.
    static void apply_slope(std::span<float> half, std::span<const float> slope, bool falling) {
        const std::size_t silent = (half.size() - slope.size()) / 2;
        for (std::size_t i = 0; i < silent + slope.size(); ++i) {
            half[falling ? half.size() - 1 - i : i] *= i < silent ? 0.0F : slope[i - silent];
        }
    }

    void read_spectra(BitReader& reader, const Mapping& mapping, std::size_t size) {
        std::array<bool, max_sound_channels> sounds{};
        for (std::uint32_t channel = 0; channel < setup_.channels; ++channel) {
            const auto& group = mapping.groups[mapping.group_of_channel[channel]];
            sounds[channel] =
                read_floor(reader, setup_.floors[group.floor], levels_[channel], size);
            spectra_[channel].assign(size, 0.0F);
        }
        auto stored = sounds;
        for (const auto& [magnitude, angle] : mapping.couplings) {
            stored[magnitude] = stored[angle] = stored[magnitude] || stored[angle];
        }
        for (std::size_t number = 0; number < mapping.groups.size(); ++number) {
            std::vector<Target> targets;
            for (std::uint32_t channel = 0; channel < setup_.channels; ++channel) {
                if (mapping.group_of_channel[channel] == number) {
                    targets.push_back({&spectra_[channel], stored[channel]});
                }
            }
            read_residue(reader, setup_.residues[mapping.groups[number].residue], targets, size);
        }
        for (auto i = mapping.couplings.size(); i-- > 0;) {
            auto& first = spectra_[mapping.couplings[i].magnitude];
            auto& second = spectra_[mapping.couplings[i].angle];
            for (std::size_t j = 0; j < size; ++j) {
                const float magnitude = first[j];
                const float angle = second[j];
                const float other =
                    (magnitude > 0) == (angle > 0) ? magnitude - angle : magnitude + angle;
                (angle > 0 ? second : first)[j] = other;
                (angle > 0 ? first : second)[j] = magnitude;
            }
        }
        for (std::uint32_t channel = 0; channel < setup_.channels; ++channel) {
            for (std::size_t i = 0; i < size; ++i) {
                spectra_[channel][i] *= sounds[channel] ? levels_[channel][i] : 0.0F;
            }
        }
    }

    /// False if the channel is silent.
    bool read_floor(BitReader& reader, const Floor& floor, std::vector<float>& levels,
                    std::size_t size) const {
        if (!reader.flag()) {
            return false;
        }
        constexpr std::array<std::int32_t, 4> ranges{256, 128, 86, 64};
        const auto range = ranges[floor.factor - 1];
        const auto width = width_of(static_cast<std::uint32_t>(range) - 1);
        std::array<std::int32_t, 65> heights{};
        heights[0] = static_cast<std::int32_t>(reader.bits(width));
        heights[1] = static_cast<std::int32_t>(reader.bits(width));
        std::size_t point = 2;
        for (const auto part : floor.parts) {
            const auto& type = floor.classes[part];
            std::uint32_t subclasses = 0;
            if (type.subclass_bits > 0) {
                subclasses = setup_.books[type.main_book].decode(reader).value_or(0);
            }
            for (std::uint32_t i = 0; i < type.dimensions; ++i) {
                const auto book = type.books[subclasses & ((1U << type.subclass_bits) - 1)];
                subclasses >>= type.subclass_bits;
                if (book) {
                    // At most max_entries, so nothing below overflows.
                    heights[point] =
                        static_cast<std::int32_t>(setup_.books[*book].decode(reader).value_or(0));
                }
                ++point;
            }
        }
        if (reader.failed()) {
            return false;
        }

        // Each height is stored as its distance from the line between its neighbours.
        std::array<bool, 65> bends{true, true};
        for (std::size_t i = 2; i < point; ++i) {
            const auto [low, high] = floor.neighbours[i];
            const auto left = static_cast<std::int32_t>(floor.places[low]);
            const auto across = static_cast<std::int32_t>(floor.places[high]) - left;
            const auto rise = heights[high] - heights[low];
            const auto risen =
                std::abs(rise) * (static_cast<std::int32_t>(floor.places[i]) - left) / across;
            const auto expected = heights[low] + (rise < 0 ? -risen : risen);
            const auto value = heights[i];
            const auto above = range - expected;
            const auto below = expected;
            auto height = expected;
            if (value != 0) {
                bends[low] = bends[high] = bends[i] = true;
                if (value >= 2 * std::min(above, below)) {
                    height = above > below ? value : range - 1 - value;
                } else {
                    height += value % 2 != 0 ? -(value + 1) / 2 : value / 2;
                }
            }
            heights[i] = std::clamp(height, 0, range - 1);
        }

        levels.resize(size);
        const auto& all_levels = floor_levels();
        const auto factor = static_cast<std::int32_t>(floor.factor);
        std::size_t x = 0;
        auto y = std::clamp(heights[0], 0, range - 1) * factor;
        for (const auto next : std::span(floor.order).subspan(1)) {
            if (!bends[next]) {
                continue;
            }
            const std::size_t end = floor.places[next];
            const auto end_y = std::clamp(heights[next], 0, range - 1) * factor;
            // A line in whole steps, rounded towards its beginning.
            const auto across = static_cast<std::int32_t>(end - x);
            const auto rise = std::abs(end_y - y);
            const auto whole = rise / across;
            const auto part = rise % across;
            const std::int32_t direction = end_y < y ? -1 : 1;
            std::int32_t error = 0;
            for (; x < std::min(end, size); ++x) {
                levels[x] = all_levels[static_cast<std::size_t>(y)];
                y += direction * whole;
                error += part;
                if (error >= across) {
                    error -= across;
                    y += direction;
                }
            }
            if (end >= size) {
                return true;
            }
            y = end_y;
        }
        for (; x < size; ++x) {
            levels[x] = all_levels[static_cast<std::size_t>(y)];
        }
        return true;
    }

    struct Target {
        std::vector<float>* spectrum = nullptr;
        bool stored = false;
    };

    /// Stops where the packet ends.
    void read_residue(BitReader& reader, const Residue& residue, std::span<const Target> targets,
                      std::size_t size) {
        if (std::ranges::none_of(targets, &Target::stored)) {
            return;
        }
        // Type 2 stores all channels as one, a value of each in turn.
        const bool joined = residue.type == 2;
        const std::size_t count = joined ? 1 : targets.size();
        const std::size_t length = joined ? size * targets.size() : size;
        const auto begin = std::min<std::size_t>(residue.begin, length);
        const auto end = std::min<std::size_t>(residue.end, length);
        const std::size_t part_size = residue.part_size;
        const std::size_t parts = end > begin ? (end - begin) / part_size : 0;
        const auto& class_book = setup_.books[residue.class_book];
        classes_.assign(count * parts, 0);
        const auto class_count = static_cast<std::uint32_t>(residue.classes.size());

        for (std::size_t pass = 0; pass < Residue::pass_count; ++pass) {
            for (std::size_t part = 0; part < parts; ++part) {
                if (pass == 0 && part % class_book.dimensions == 0) {
                    for (std::size_t i = 0; i < count; ++i) {
                        if (!joined && !targets[i].stored) {
                            continue;
                        }
                        const auto entry = class_book.decode(reader);
                        if (!entry) {
                            return;
                        }
                        auto rest = *entry;
                        for (auto j = std::size_t{class_book.dimensions}; j-- > 0;) {
                            if (part + j < parts) {
                                classes_[i * parts + part + j] =
                                    static_cast<std::uint8_t>(rest % class_count);
                            }
                            rest /= class_count;
                        }
                    }
                }
                for (std::size_t i = 0; i < count; ++i) {
                    if (!joined && !targets[i].stored) {
                        continue;
                    }
                    const auto book = residue.classes[classes_[i * parts + part]][pass];
                    if (!book) {
                        continue;
                    }
                    const std::size_t first = begin + part * part_size;
                    const auto add = [&](std::size_t place, float value) {
                        if (joined) {
                            (*targets[place % targets.size()].spectrum)[place / targets.size()] +=
                                value;
                        } else {
                            (*targets[i].spectrum)[place] += value;
                        }
                    };
                    if (!read_part(reader, setup_.books[*book], residue.type == 0, first, part_size,
                                   add)) {
                        return;
                    }
                }
            }
        }
    }

    /// False if the packet ends.
    template <typename Add>
    static bool read_part(BitReader& reader, const Codebook& book, bool spread, std::size_t first,
                          std::size_t size, Add add) {
        // The values of a vector lie side by side, or as far apart as there are vectors.
        const std::size_t vectors =
            spread ? size / book.dimensions : (size + book.dimensions - 1) / book.dimensions;
        for (std::size_t i = 0; i < vectors; ++i) {
            const auto entry = book.decode(reader);
            if (!entry) {
                return false;
            }
            book.vector(*entry, [&](std::size_t j, float value) {
                const auto place = spread ? i + j * vectors : i * book.dimensions + j;
                if (place < size) {
                    add(first + place, value);
                }
                return place < size;
            });
        }
        return true;
    }

    const Setup& setup_;
    std::array<Transform, 2> transforms_;
    std::array<std::vector<float>, 2> slopes_; ///< Rising, by size of block.
    std::array<std::uint32_t, 2> kept_{};
    std::size_t kept_count_ = 0;
    std::vector<std::vector<float>> levels_; ///< By channel, like the next ones.
    std::vector<std::vector<float>> spectra_;
    std::vector<std::uint8_t> classes_; ///< Of the parts of a residue.
    std::vector<float> block_;
    std::array<std::vector<float>, 2> tails_; ///< The faded second half of the last block.
    std::size_t last_size_ = 0;               ///< 0 before the first block.
};

} // namespace

std::optional<OggInfo> read_ogg_info(std::span<const std::byte> file) {
    Setup setup;
    std::optional<std::uint32_t> stream;
    std::int64_t end = 0;
    Page page;
    while (next_page(file, page, false) == PageStatus::good) {
        if (!stream && !page.sizes.empty()) {
            const auto packet = page.data.first(std::to_integer<std::size_t>(page.sizes[0]));
            if (is_header(packet, 1)) {
                if (!read_identification(packet, setup).empty()) {
                    return std::nullopt;
                }
                stream = page.stream;
            }
        }
        if (stream == page.stream) {
            end = std::max(end, page.position);
        }
    }
    if (!stream) {
        return std::nullopt;
    }
    return OggInfo{setup.sample_rate, setup.channels, static_cast<double>(end) / setup.sample_rate};
}

SoundResult read_ogg(std::span<const std::byte> file) {
    if (file.size() < 4 || !is_chunk_id(file.first(4), "OggS")) {
        return {{}, "this isn't an OGG file"};
    }
    const std::string damaged = "the OGG file is damaged";
    Setup setup;
    std::optional<std::uint32_t> stream;
    std::unique_ptr<Decoder> decoder;
    std::size_t headers = 0;
    std::vector<std::byte> packet;
    bool open = false; // The packet goes on.
    Sound sound;
    std::optional<std::int64_t> start; // The position of the first frame that was decoded.
    std::optional<std::int64_t> end;   // Where the file says that the sound ends.

    for (bool last = false; !last;) {
        Page page;
        const auto status = next_page(file, page);
        // Other data can follow the sound.
        if (status == PageStatus::ended ||
            (status == PageStatus::unknown && !sound.values.empty())) {
            break;
        }
        if (status != PageStatus::good) {
            return {{}, damaged};
        }
        if (!stream && !page.continues && !page.sizes.empty() &&
            is_header(page.data.first(std::to_integer<std::size_t>(page.sizes[0])), 1)) {
            stream = page.stream;
        }
        if (stream != page.stream) {
            continue;
        }
        last = page.last;
        if (!page.continues) {
            packet.clear();
            open = true;
        }
        // The rest of a packet whose beginning is missing is left out.
        bool usable = open;
        bool ends_packet = false;
        std::size_t first = 0;
        for (const auto part : page.sizes) {
            const auto size = std::to_integer<std::size_t>(part);
            if (usable) {
                const auto bytes = page.data.subspan(first, size);
                packet.insert(packet.end(), bytes.begin(), bytes.end());
            }
            first += size;
            if (size == 255) {
                continue;
            }
            if (usable) {
                std::string error;
                if (headers == 0) {
                    error = read_identification(packet, setup);
                } else if (headers == 1) {
                    error = is_header(packet, 3) ? "" : damaged; // Comments.
                } else if (headers == 2) {
                    error = is_header(packet, 5) ? read_setup(packet, setup) : damaged;
                    if (error.empty()) {
                        decoder = std::make_unique<Decoder>(setup);
                    }
                } else {
                    decoder->decode(packet, sound.values);
                    ends_packet = true;
                    if (sound.values.size() > max_values) {
                        return {{}, "the OGG file is too long"};
                    }
                }
                if (!error.empty()) {
                    return {{}, error};
                }
                ++headers;
            }
            packet.clear();
            usable = true;
        }
        open = usable;
        constexpr auto max_position = std::int64_t{1} << 60;
        if (ends_packet && page.position >= 0 && page.position < max_position) {
            const auto decoded =
                static_cast<std::int64_t>(sound.values.size() / decoder->channels());
            if (!start) {
                // If there is only one page, all that is too much is at the end.
                start = last ? 0 : page.position - decoded;
            }
            if (last) {
                end = page.position;
            }
        }
    }
    if (!stream) {
        return {{}, "the OGG file has no Vorbis sound"};
    }
    if (!decoder) {
        return {{}, damaged};
    }
    sound.sample_rate = setup.sample_rate;
    sound.channels = static_cast<std::uint32_t>(decoder->channels());
    // Files cut the blocks at their ends to the right length. What lies before position 0 isn't
    // heard either.
    const auto frames = static_cast<std::int64_t>(sound.frames());
    if (end && start && *end - *start < frames) {
        const auto kept = std::max<std::int64_t>(*end - *start, 0);
        sound.values.resize(static_cast<std::size_t>(kept) * sound.channels);
    }
    if (start && *start < 0) {
        const auto unheard = std::min(static_cast<std::size_t>(-*start), sound.frames());
        sound.values.erase(sound.values.begin(),
                           sound.values.begin() +
                               static_cast<std::ptrdiff_t>(unheard * sound.channels));
    }
    if (sound.values.empty()) {
        return {{}, "the OGG file has no sound"};
    }
    return {std::move(sound), {}};
}

} // namespace tracker::formats
