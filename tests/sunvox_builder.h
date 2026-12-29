#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string_view>
#include <vector>

namespace tracker::tests {

/// Assembles SunVox files for tests.
class SunvoxBuilder {
public:
    SunvoxBuilder& chunk(std::string_view id, const std::vector<std::byte>& data = {}) {
        header(id, static_cast<std::uint32_t>(data.size()));
        bytes_.insert(bytes_.end(), data.begin(), data.end());
        return *this;
    }

    /// A chunk of 32-bit values.
    SunvoxBuilder& values(std::string_view id, std::initializer_list<std::int32_t> values) {
        header(id, static_cast<std::uint32_t>(values.size() * 4));
        for (const auto value : values) {
            add_u32(static_cast<std::uint32_t>(value));
        }
        return *this;
    }

    /// A chunk of single bytes.
    SunvoxBuilder& bytes(std::string_view id, std::initializer_list<int> values) {
        header(id, static_cast<std::uint32_t>(values.size()));
        for (const auto value : values) {
            bytes_.push_back(static_cast<std::byte>(value));
        }
        return *this;
    }

    SunvoxBuilder& text(std::string_view id, std::string_view text) {
        header(id, static_cast<std::uint32_t>(text.size() + 1));
        add_text(text);
        bytes_.push_back(std::byte{0});
        return *this;
    }

    /// Only a chunk's ID and size, whatever follows.
    SunvoxBuilder& header(std::string_view id, std::uint32_t size) {
        add_text(id);
        add_u32(size);
        return *this;
    }

    [[nodiscard]] const std::vector<std::byte>& file() const { return bytes_; }

private:
    void add_text(std::string_view text) {
        for (const char c : text) {
            bytes_.push_back(static_cast<std::byte>(c));
        }
    }
    void add_u32(std::uint32_t value) {
        for (unsigned shift = 0; shift < 32; shift += 8) {
            bytes_.push_back(static_cast<std::byte>(value >> shift & 0xFFU));
        }
    }

    std::vector<std::byte> bytes_;
};

/// A song with an output, an empty slot, a generator with data, a pattern, an empty pattern slot
/// and a clone. It imports without issues.
inline std::vector<std::byte> small_song() {
    SunvoxBuilder b;
    b.chunk("SVOX").values("VERS", {0x02010400}).values("BVER", {0x01090000});
    b.values("BPM ", {140}).values("SPED", {3}).values("TGRD", {4}).values("GVOL", {90});
    b.values("REPS", {16});
    b.values("FLGS", {1}).values("SFGS", {0x15});
    b.text("NAME", "Test song");

    b.bytes("PDTA", {61,  129, 3, 0, 0x01, 0x02, 0x34, 0x12, // Line 0, track 0
                     0,   0,   0, 0, 0,    0,    0,    0,    // Line 0, track 1
                     0,   0,   0, 0, 0,    0,    0,    0,    // Line 1, track 0
                     128, 0,   0, 0, 0,    0,    0,    0});  // Line 1, track 1
    b.text("PNME", "Intro").values("PCHN", {2}).values("PLIN", {2}).values("PYSZ", {32});
    b.values("PFLG", {1}).chunk("PICO", std::vector<std::byte>(32));
    b.bytes("PFGC", {1, 2, 3}).bytes("PBGC", {4, 5, 6});
    b.values("PFFF", {0}).values("PXXX", {-4}).values("PYYY", {8}).chunk("PEND");
    b.chunk("PEND");
    b.values("PPAR", {0}).values("PFFF", {1}).values("PXXX", {16}).values("PYYY", {0});
    b.chunk("PEND");

    b.values("SFFF", {0x43}).text("SNAM", "Output").values("SLNK", {2, -1}).chunk("SEND");
    b.chunk("SEND");
    b.values("SFFF", {0x49}).text("SNAM", "Lead").text("STYP", "Generator");
    b.values("SFIN", {-20}).values("SREL", {12}).values("SXXX", {100}).values("SYYY", {-200});
    b.values("SZZZ", {1}).values("SSCL", {300}).bytes("SCOL", {7, 8, 9}).chunk("SLNK");
    b.values("CVAL", {128}).values("CVAL", {-1}).values("SMII", {0});
    b.values("CHNK", {2}).values("CHNM", {1}).bytes("CHDT", {10, 20, 30});
    b.values("CHFF", {1}).values("CHFR", {22050}).chunk("SEND");
    return b.file();
}

inline std::vector<std::byte> small_module() {
    SunvoxBuilder b;
    b.chunk("SSYN").values("VERS", {1}).values("SFFF", {0x51}).text("SNAM", "Room");
    b.text("STYP", "Echo").values("SFIN", {0}).values("SREL", {0});
    b.values("CVAL", {256}).values("CVAL", {128}).chunk("SEND");
    return b.file();
}

} // namespace tracker::tests
