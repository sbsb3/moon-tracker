#pragma once

#include "formats/xm_reader.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

/// Small XM and MOD files for tests and as starting inputs for the fuzz targets.
namespace tracker::tests {

class ByteWriter {
public:
    std::vector<std::byte> bytes;

    void u8(std::uint32_t value) { bytes.push_back(static_cast<std::byte>(value & 0xFFU)); }
    void u16(std::uint32_t value) {
        u8(value);
        u8(value >> 8U);
    }
    void u32(std::uint32_t value) {
        u16(value);
        u16(value >> 16U);
    }
    void big_u16(std::uint32_t value) {
        u8(value >> 8U);
        u8(value);
    }
    void text(std::string_view text, std::size_t size) {
        for (std::size_t i = 0; i < size; ++i) {
            u8(i < text.size() ? static_cast<unsigned char>(text[i]) : 0U);
        }
    }
    void zeros(std::size_t count) { bytes.resize(bytes.size() + count); }
};

/// Two instruments: a loud wave of 32 frames that repeats, and the same with a volume envelope that
/// waits until the note ends and then takes long. The second one has a volume of 32, is to the left
/// and an octave higher.
inline std::vector<std::byte> write_xm(const formats::XmSong& song) {
    ByteWriter out;
    out.text("Extended Module: ", 17);
    out.text(song.name, 20);
    out.u8(0x1A);
    out.text("Tests", 20);
    out.u16(0x0104);
    out.u32(276);
    out.u16(static_cast<std::uint32_t>(song.orders.size()));
    out.u16(song.restart);
    out.u16(song.channels);
    out.u16(static_cast<std::uint32_t>(song.patterns.size()));
    out.u16(2);
    out.u16(song.linear_slides ? 1 : 0);
    out.u16(song.speed);
    out.u16(song.bpm);
    for (std::size_t i = 0; i < 256; ++i) {
        out.u8(i < song.orders.size() ? song.orders[i] : 0U);
    }
    for (std::size_t p = 0; p < song.patterns.size(); ++p) {
        ByteWriter cells;
        for (std::uint32_t row = 0; row < song.patterns[p].rows; ++row) {
            for (std::uint32_t c = 0; c < song.channels; ++c) {
                const auto cell = song.cell(p, row, c);
                const bool whole = cell.note != 0 && cell.instrument != 0;
                if (!whole) { // Only what is there, behind a byte that says so.
                    cells.u8(0x80U | (cell.note != 0 ? 1U : 0U) | (cell.instrument != 0 ? 2U : 0U) |
                             (cell.volume != 0 ? 4U : 0U) | (cell.effect != 0 ? 8U : 0U) |
                             (cell.parameter != 0 ? 16U : 0U));
                }
                for (const auto field :
                     {cell.note, cell.instrument, cell.volume, cell.effect, cell.parameter}) {
                    if (whole || field != 0) {
                        cells.u8(field);
                    }
                }
            }
        }
        out.u32(9);
        out.u8(0);
        out.u16(song.patterns[p].rows);
        out.u16(static_cast<std::uint32_t>(cells.bytes.size()));
        out.bytes.insert(out.bytes.end(), cells.bytes.begin(), cells.bytes.end());
    }
    for (const bool second : {false, true}) {
        out.u32(263);
        out.text(second ? "Pad" : "Lead", 22);
        out.u8(0);
        out.u16(1);
        out.u32(40);
        out.zeros(96); // All notes play the first sample.
        for (const std::uint32_t value : {0U, 64U, 10U, 64U, 20U, 32U}) {
            out.u16(value);
        }
        out.zeros(48 - 12 + 48);
        out.u8(second ? 3U : 0U); // Points of the envelopes.
        out.u8(0);
        out.u8(1); // The point where it waits.
        out.zeros(5);
        out.u8(second ? 3U : 0U); // On, and waits.
        out.zeros(1);
        out.zeros(4); // Vibrato.
        out.u16(second ? 256U : 0U);
        out.zeros(263 - 241);
        out.u32(64);
        out.u32(0);
        out.u32(64);
        out.u8(second ? 32U : 64U);
        out.u8(0);
        out.u8(0x11); // 16 bits, with a loop.
        out.u8(second ? 64U : 128U);
        out.u8(second ? 12U : 0U);
        out.u8(0);
        out.text("Wave", 22);
        std::int32_t before = 0;
        for (std::int32_t i = 0; i < 32; ++i) {
            const std::int32_t value = i < 16 ? 16000 : -16000;
            out.u16(static_cast<std::uint32_t>(value - before));
            before = value;
        }
    }
    return out.bytes;
}

/// A song of ProTracker with four channels. The first sample is a wave of 32 frames that repeats,
/// with a volume of 48 and a finetune of -1.
inline std::vector<std::byte> write_mod(const formats::XmSong& song,
                                        std::string_view mark = "M.K.") {
    constexpr std::uint32_t periods[] = {856, 808, 762, 720, 678, 640,
                                         604, 570, 538, 508, 480, 453};
    ByteWriter out;
    out.text(song.name, 20);
    for (int i = 0; i < 31; ++i) {
        out.text(i == 0 ? "Lead" : "", 22);
        out.big_u16(i == 0 ? 16U : 0U);
        out.u8(i == 0 ? 15U : 0U);
        out.u8(i == 0 ? 48U : 0U);
        out.big_u16(0);
        out.big_u16(i == 0 ? 16U : 1U);
    }
    out.u8(static_cast<std::uint32_t>(song.orders.size()));
    out.u8(song.restart);
    for (std::size_t i = 0; i < 128; ++i) {
        out.u8(i < song.orders.size() ? song.orders[i] : 0U);
    }
    out.text(mark, 4);
    for (std::size_t p = 0; p < song.patterns.size(); ++p) {
        for (std::uint32_t row = 0; row < 64; ++row) {
            for (std::uint32_t c = 0; c < song.channels; ++c) {
                const auto cell = song.cell(p, row, c);
                std::uint32_t period = 0;
                if (cell.note >= 37) { // Three octaves, from there on.
                    period = periods[(cell.note - 37U) % 12] >> ((cell.note - 37U) / 12);
                }
                out.u8((cell.instrument & 0xF0U) | period >> 8U);
                out.u8(period);
                out.u8((cell.instrument & 0x0FU) << 4U | cell.effect);
                out.u8(cell.parameter);
            }
        }
    }
    for (int i = 0; i < 32; ++i) {
        out.u8(i < 16 ? 100U : 156U);
    }
    return out.bytes;
}

/// A song with one pattern, which `cells` begins. They come row by row.
inline formats::XmSong small_xm(std::uint32_t channels, std::uint32_t rows,
                                std::vector<formats::XmCell> cells) {
    formats::XmSong song;
    song.name = "Test";
    song.linear_slides = true;
    song.channels = channels;
    song.orders = {0};
    song.patterns.push_back({rows, std::move(cells)});
    return song;
}

} // namespace tracker::tests
