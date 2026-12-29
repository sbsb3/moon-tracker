#include "formats/flac_reader.h"

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <ostream> // doctest prints strings with it.
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace tracker;
using formats::read_flac;

namespace {

using Bytes = std::vector<std::byte>;
using List = std::vector<float>;

/// With the highest bit first.
class BitWriter {
public:
    void bits(std::int64_t value, std::uint32_t count) {
        while (count-- > 0) {
            if (used_ == 0) {
                bytes.push_back(std::byte{0});
            }
            used_ = (used_ + 1) % 8;
            if ((value >> count & 1) != 0) {
                bytes.back() |= std::byte{1} << ((8 - used_) % 8);
            }
        }
    }
    void align() { used_ = 0; }

    Bytes bytes;

private:
    std::uint32_t used_ = 0;
};

std::uint32_t checksum(const Bytes& bytes, std::uint32_t width, std::uint32_t polynomial) {
    std::uint32_t value = 0;
    for (const auto byte : bytes) {
        value ^= std::to_integer<std::uint32_t>(byte) << (width - 8);
        for (int i = 0; i < 8; ++i) {
            const bool carry = (value >> (width - 1) & 1U) != 0;
            value = (value << 1 ^ (carry ? polynomial : 0U)) & ((1U << width) - 1);
        }
    }
    return value;
}

struct File {
    std::int64_t rate = 32000;
    std::int64_t channels = 1;
    std::int64_t bits = 16;
    std::int64_t frames = 0;
    std::int64_t info_size = 34;
};

Bytes start(const File& file) {
    BitWriter writer;
    for (const char c : std::string("fLaC")) {
        writer.bits(c, 8);
    }
    writer.bits(4, 8); // A comment, which isn't the last block.
    writer.bits(3, 24);
    writer.bits(0x616263, 24);
    writer.bits(0x80, 8);
    writer.bits(file.info_size, 24);
    writer.bits(0, 40);
    writer.bits(0, 40);
    writer.bits(file.rate, 20);
    writer.bits(file.channels - 1, 3);
    writer.bits(file.bits - 1, 5);
    writer.bits(file.frames, 36);
    for (int i = 0; i < 16; ++i) {
        writer.bits(0, 8); // The MD5 sum isn't checked.
    }
    return writer.bytes;
}

/// `assignment` is the number of channels minus one, or how two of them are joined.
Bytes block(std::int64_t frames, std::int64_t assignment,
            const std::function<void(BitWriter&)>& channels) {
    BitWriter writer;
    writer.bits(0xFFF8, 16);
    writer.bits(7, 4); // The size follows in 16 bits.
    writer.bits(0, 4);
    writer.bits(assignment, 4);
    writer.bits(0, 4);
    writer.bits(0xC2A2, 16); // A number of two bytes.
    writer.bits(frames - 1, 16);
    writer.bits(checksum(writer.bytes, 8, 0x07), 8);
    channels(writer);
    writer.align();
    writer.bits(checksum(writer.bytes, 16, 0x8005), 16);
    return writer.bytes;
}

Bytes operator+(Bytes a, const Bytes& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

/// The kind of a channel, without unused bits.
void kind(BitWriter& writer, std::int64_t type) { writer.bits(type << 1, 8); }

void plain(BitWriter& writer, const std::vector<std::int64_t>& values, std::uint32_t bits) {
    kind(writer, 1);
    for (const auto value : values) {
        writer.bits(value, bits);
    }
}

/// In one part, with this many low bits stored as they are.
void residual(BitWriter& writer, const std::vector<std::int64_t>& values, std::uint32_t low) {
    writer.bits(0, 6);
    writer.bits(low, 4);
    for (const auto value : values) {
        const auto folded = value < 0 ? -value * 2 - 1 : value * 2;
        writer.bits(0, static_cast<std::uint32_t>(folded >> low));
        writer.bits(1, 1);
        writer.bits(folded, low);
    }
}

/// Values of 16 bits.
List scaled(const std::vector<int>& values) {
    List list;
    for (const int value : values) {
        list.push_back(static_cast<float>(value) / 32768.0F);
    }
    return list;
}

List read(const Bytes& file) {
    const auto result = read_flac(file);
    CHECK(result.error == "");
    return result.value ? result.value->values : List{};
}

Bytes from_hex(std::string_view text) {
    const auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    Bytes bytes;
    for (std::size_t i = 0; i + 1 < text.size(); i += 2) {
        bytes.push_back(static_cast<std::byte>(digit(text[i]) * 16 + digit(text[i + 1])));
    }
    return bytes;
}

/// Written by FFmpeg from the values in the test below, without its comments.
constexpr std::string_view real_file =
    "664c61438000002200a000a00001d40001d407d002f0000000a0e212b74f994dbc0417967ac34bc2"
    "faaffff86898009f7646f63c7b81bdf15f105e73d05fffbfffbfbe03098290b32f4c734cdd3a4f13"
    "e44188a12a268500a815a2d45c0bc182310658cc19a340688d51a834c6a0d31a8344670cd1923246"
    "18be1762d4590ab1462784b09110e7e9ec759c86c19a6116c5693e48908f67536994bb552751487c"
    "c6af77cff27df38ce7bb5f33e1fe286526a7f55ab8586b436f2eb5f290a928945961800000000641"
    "c0f3bdbe5ba4eb7bbf1fd1f73e3fbff9a0342a87d18a4149a96d2fa6d4f29fd44a8b526a6d4eaa35"
    "3ea9553aa554aa754fa9d52ea4d43a834fa9cd35a594a291d1ca2b42e82ffbf9fd7ef7ade678146e"
    "c78ee06ef89f105e73d03fffffffbfbe03097294b32f0c8348dd3a4f03e84108b12a264508a715c2"
    "d45b8bd180314658cb19c33c690d51a6350698d31a8340678cc194324610bf1742d8590aa1482744"
    "b09110c7f1ea761c86b99c6096e5693c49106f77536596ba55a751286cceab77d0f1fe338be7bb6f"
    "2fe2fde86527a7d55eb7d86b456eeebdf190a929944962800000000645bff3fdae5fa3eb7bcf1bd2"
    "f6fe3fc3f8a0542687d19a3f49e9652fa6f4eea0543a8b52ea654faa153ea9d52aa7546a7550a9b5"
    "32a4543a854f69d534a594a69151da2942e837f9fa7d5ef7afe5f830b749";

} // namespace

TEST_CASE("a FLAC file from another program is read") {
    const auto file = from_hex(real_file);
    const auto result = read_flac(file);
    REQUIRE(result.value);
    CHECK(result.value->sample_rate == 32000);
    CHECK(result.value->channels == 2);
    CHECK(result.value->fits_16_bits);
    std::vector<int> expected;
    for (int i = 0; i < 160; ++i) {
        const int x = i % 100;
        const int left = (8 * x * (100 - x) - 10000) * (i < 100 ? 1 : -1) + i * 7919 % 5;
        expected.push_back(left);
        expected.push_back(left >> 1);
    }
    CHECK(result.value->values == scaled(expected));

    // Cut anywhere, it has no whole block. With a byte changed, a checksum is wrong.
    for (std::size_t size = 0; size < file.size(); ++size) {
        CHECK_FALSE(read_flac(std::span(file).first(size)).value);
    }
    for (std::size_t i = 42; i < file.size(); ++i) {
        auto changed = file;
        changed[i] ^= std::byte{0x10};
        CHECK_FALSE(read_flac(changed).value);
    }
}

TEST_CASE("every way to store a FLAC channel is read") {
    const auto file = [](std::int64_t frames, const std::function<void(BitWriter&)>& channel) {
        return start({}) + block(frames, 0, channel);
    };
    CHECK(read(file(3, [](BitWriter& w) {
              kind(w, 0);
              w.bits(-7, 16);
          })) == scaled({-7, -7, -7}));
    CHECK(read(file(3, [](BitWriter& w) { plain(w, {-32768, 5, 32767}, 16); })) ==
          scaled({-32768, 5, 32767}));
    // Two lowest bits that are always 0.
    CHECK(read(file(2, [](BitWriter& w) {
              w.bits(0b0000'0011, 8);
              w.bits(0b01, 2);
              w.bits(-3, 14);
              w.bits(4, 14);
          })) == scaled({-12, 16}));
    // Polynomials of every order. The first values are 1, 8, 27 and 64.
    const std::vector<std::vector<std::int64_t>> residuals{
        {1, 8, 27, 64, 125}, {7, 19, 37, 61}, {12, 18, 24}, {6, 6}, {0}};
    for (std::size_t order = 0; order < residuals.size(); ++order) {
        CAPTURE(order);
        for (const std::uint32_t low : {0U, 3U}) {
            CHECK(read(file(5, [&](BitWriter& w) {
                      kind(w, 8 + static_cast<std::int64_t>(order));
                      for (std::size_t i = 0; i < order; ++i) {
                          w.bits(static_cast<std::int64_t>((i + 1) * (i + 1) * (i + 1)), 16);
                      }
                      residual(w, residuals[order], low);
                  })) == scaled({1, 8, 27, 64, 125}));
        }
    }
    // One and a half times the last value, minus half of the one before.
    CHECK(read(file(4, [](BitWriter& w) {
              kind(w, 33);
              w.bits(100, 16);
              w.bits(-101, 16);
              w.bits(4 - 1, 4);
              w.bits(1, 5);
              w.bits(3, 4);
              w.bits(-1, 4);
              residual(w, {0, -1}, 1);
          })) == scaled({100, -101, -202, -254}));
    // Parts of their own: the first with 5 bits for each value, the second with none.
    CHECK(read(file(4, [](BitWriter& w) {
              kind(w, 8);
              w.bits(1, 2);
              w.bits(1, 4);
              w.bits(31, 5);
              w.bits(5, 5);
              w.bits(-16, 5);
              w.bits(15, 5);
              w.bits(31, 5);
              w.bits(0, 5);
          })) == scaled({-16, 15, 0, 0}));
}

TEST_CASE("FLAC channels are joined") {
    const auto joined = [](std::int64_t assignment, std::int64_t a, std::int64_t b) {
        return read(start({.channels = 2}) + block(1, assignment, [&](BitWriter& w) {
                        plain(w, {a}, assignment == 9 ? 17 : 16);
                        plain(w, {b}, assignment == 8 || assignment == 10 ? 17 : 16);
                    }));
    };
    CHECK(joined(1, 100, -31) == scaled({100, -31}));
    CHECK(joined(8, 100, 131) == scaled({100, -31}));
    CHECK(joined(9, 131, -31) == scaled({100, -31}));
    CHECK(joined(10, 34, 131) == scaled({100, -31}));
    CHECK(joined(9, 65535, -32768) == scaled({32767, -32768}));

    const auto three = start({.channels = 3}) + block(1, 2, [](BitWriter& w) {
                           plain(w, {1}, 16);
                           plain(w, {2}, 16);
                           plain(w, {3}, 16);
                       });
    CHECK(read(three) == scaled({1, 2}));
}

TEST_CASE("FLAC files have other sizes of values") {
    for (const std::int64_t bits : {4, 8, 12, 20, 24, 32}) {
        CAPTURE(bits);
        const auto low = -(std::int64_t{1} << (bits - 1));
        const auto result =
            read_flac(start({.bits = bits}) + block(3, 0, [&](BitWriter& w) {
                          plain(w, {low, 0, -low / 2}, static_cast<std::uint32_t>(bits));
                      }));
        REQUIRE(result.value);
        CHECK(result.value->values == List{-1, 0, 0.5F});
        CHECK(result.value->fits_16_bits == (bits <= 16));
    }
}

TEST_CASE("a FLAC file is as long as it says, or as its blocks") {
    const auto one = block(2, 0, [](BitWriter& w) { plain(w, {1, 2}, 16); });
    CHECK(read(start({}) + one + one) == scaled({1, 2, 1, 2}));
    CHECK(read(start({.frames = 3}) + one + one) == scaled({1, 2, 1}));
    CHECK(read(start({.frames = 9}) + one) == scaled({1, 2})); // It ends early.
    const Bytes other(100, std::byte{'T'});
    CHECK(read(start({}) + one + other) == scaled({1, 2}));
    CHECK(read(start({.frames = 2}) + one + other) == scaled({1, 2}));
    CHECK(read_flac(start({.frames = 4}) + one + other).error == "the FLAC file is damaged");
}

TEST_CASE("bad FLAC files are rejected") {
    const auto one = block(1, 0, [](BitWriter& w) { plain(w, {1}, 16); });
    for (const auto& bad :
         {File{.rate = 0}, File{.rate = 0xFFFFF}, File{.bits = 3}, File{.info_size = 33},
          File{.info_size = 0xFFFFFF}, File{.channels = 2}, File{.bits = 24, .frames = 5}}) {
        const auto result = read_flac(start(bad) + one);
        CHECK_FALSE(result.value);
        CHECK_FALSE(result.error.empty());
    }
    CHECK_FALSE(read_flac(start({})).value);

    const auto rejected = [](std::int64_t frames, const std::function<void(BitWriter&)>& channel) {
        // Enough bytes that it can't be taken for a file that ends early.
        auto file = start({.frames = 100}) + block(frames, 0, channel);
        file.resize(file.size() + 100, std::byte{0x55});
        return read_flac(file).error == "the FLAC file is damaged";
    };
    const std::function<void(BitWriter&)> nothing = [](BitWriter&) {};
    CHECK(rejected(4, [](BitWriter& w) { kind(w, 2); }));      // An unknown kind.
    CHECK(rejected(4, [](BitWriter& w) { kind(w, 13); }));     // The same.
    CHECK(rejected(4, [](BitWriter& w) { w.bits(0x80, 8); })); // A bit that has to be 0.
    CHECK(rejected(4, [](BitWriter& w) { w.bits(0b0000'0011'0000'0000'0000'0000'0001, 28); }));
    CHECK(rejected(2, [](BitWriter& w) { kind(w, 11); })); // More first values than there are.
    CHECK(rejected(2, [](BitWriter& w) { kind(w, 63); }));
    CHECK(rejected(3, [](BitWriter& w) {
        kind(w, 8);
        w.bits(1, 6); // Two parts of three values.
    }));
    CHECK(rejected(3, [](BitWriter& w) {
        kind(w, 8);
        w.bits(2, 2); // An unknown method.
    }));
    // A prediction that leaves the range of 16 bits.
    CHECK(rejected(2, [](BitWriter& w) {
        kind(w, 9);
        w.bits(32767, 16);
        residual(w, {1}, 0);
    }));
    // Factors that move to the left.
    CHECK(rejected(2, [](BitWriter& w) {
        kind(w, 32);
        w.bits(1, 16);
        w.bits(3, 4);
        w.bits(-1, 5);
        w.bits(1, 4);
        residual(w, {0}, 0);
    }));
    CHECK(read_flac(start({}) + block(1, 11, nothing) + Bytes(100)).error ==
          "the FLAC file is damaged");
}
