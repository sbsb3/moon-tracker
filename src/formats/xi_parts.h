#pragma once

#include "formats/byte_reader.h"
#include "formats/xi_reader.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

/// What XI instruments and XM songs store in the same way.
namespace tracker::formats {

inline constexpr std::size_t xi_name_size = 22;
inline constexpr std::size_t xi_sample_header_size = 40;

/// Up to the first byte that is 0. The files don't say which characters they use beyond ASCII.
[[nodiscard]] std::string read_xi_name(std::span<const std::byte> bytes);

/// The next fields of a header. What lies beyond its end is 0.
class XiFields {
public:
    explicit XiFields(std::span<const std::byte> bytes) : reader_(bytes) {}

    std::uint8_t u8() { return reader_.read_u8().value_or(0); }
    std::int8_t i8() { return static_cast<std::int8_t>(u8()); }
    std::uint16_t u16() { return reader_.read_u16().value_or(0); }
    std::uint32_t u32() { return reader_.read_u32().value_or(0); }
    std::string name(std::size_t size = xi_name_size) {
        return read_xi_name(reader_.read_bytes(size).value_or(std::span<const std::byte>{}));
    }

private:
    ByteReader reader_;
};

/// From the samples of the notes to the fadeout.
void read_xi_settings(XiFields& fields, XiInstrument& instrument);

struct XiSampleLayout {
    std::uint32_t size = 0; ///< Bytes in the file.
    bool known = true;
    bool in_halves = false; ///< The left channel comes first, then the right one.
    std::uint8_t reserved = 0;
};

[[nodiscard]] XiSampleLayout read_xi_sample_header(std::span<const std::byte> header,
                                                   bool from_sunvox, XiSample& sample);
/// `bytes` can be shorter than the layout says.
void read_xi_values(XiSample& sample, const XiSampleLayout& layout,
                    std::span<const std::byte> bytes);

} // namespace tracker::formats
