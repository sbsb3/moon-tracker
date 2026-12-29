// Writes starting inputs for the fuzz targets, so that few binary files need to be
// committed.

#include "app/theme.h"
#include "formats/file_io.h"
#include "formats/midi_file.h"
#include "formats/project_file.h"
#include "formats/zip.h"
#include "tests/playback_songs.h"
#include "tests/project_example.h"
#include "tests/sunvox_builder.h"
#include "tests/xm_data.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

bool write(const std::filesystem::path& path, const std::vector<std::byte>& bytes) {
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    return file.good();
}

/// A project or module as a whole file and as the JSON in it.
bool write_both(const std::filesystem::path& folder, const std::string& name,
                const tracker::formats::WrittenProject& file) {
    const auto contents = tracker::formats::list_zip(file.bytes);
    if (contents.entries.empty()) {
        return false;
    }
    const auto json = tracker::formats::read_zip_entry(contents.entries[0]);
    return json && write(folder / name, file.bytes) && write(folder / (name + ".json"), *json);
}

bool write_projects(const std::filesystem::path& folder, const std::string& name,
                    const tracker::core::Project& project) {
    return write_both(folder, name, tracker::formats::write_project(project));
}

/// A few frames, with the extended header if `format` asks for it.
std::vector<std::byte> small_wav(std::uint32_t format, std::uint32_t channels, std::uint32_t bits) {
    const bool extended = format == 0xFFFE;
    const std::uint32_t header = extended ? 40 : 16;
    const std::uint32_t sound = channels * bits;
    std::vector<std::byte> bytes(28 + header + sound, std::byte{0x40});
    const auto text = [&](std::size_t offset, const char* id) {
        for (std::size_t i = 0; i < 4; ++i) {
            bytes[offset + i] = static_cast<std::byte>(id[i]);
        }
    };
    text(0, "RIFF");
    text(8, "WAVE");
    text(12, "fmt ");
    tracker::tests::put(bytes, 16, header, 4);
    tracker::tests::put(bytes, 20, format, 2);
    tracker::tests::put(bytes, 22, channels, 2);
    tracker::tests::put(bytes, 24, 44100U, 4);
    tracker::tests::put(bytes, 34, bits, 2);
    if (extended) {
        tracker::tests::put(bytes, 44, 3U, 2);
    }
    text(20 + header, "data");
    tracker::tests::put(bytes, 24 + header, sound, 4);
    return bytes;
}

/// A few frames. `compression` is empty for the older kind of file.
std::vector<std::byte> small_aiff(const std::string& compression, std::uint32_t bits) {
    std::vector<std::byte> bytes;
    const auto text = [&](const std::string& id) {
        for (const char c : id) {
            bytes.push_back(static_cast<std::byte>(c));
        }
    };
    const auto number = [&](std::uint32_t value, std::uint32_t size) {
        while (size-- > 0) {
            bytes.push_back(static_cast<std::byte>(value >> (8 * size)));
        }
    };
    const std::uint32_t frames = 8;
    const std::uint32_t sound = frames * 2 * bits / 8;
    text("FORM");
    number(0, 4);
    text(compression.empty() ? "AIFFCOMM" : "AIFCCOMM");
    number(compression.empty() ? 18 : 24, 4);
    number(2, 2);
    number(frames, 4);
    number(bits, 2);
    number(0x400E, 2); // 44100 as a float of 80 bits.
    number(0xAC440000, 4);
    number(0, 4);
    if (!compression.empty()) {
        text(compression);
        number(0, 2); // An empty name.
    }
    text("SSND");
    number(8 + sound, 4);
    number(0, 4);
    number(0, 4);
    bytes.resize(bytes.size() + sound, std::byte{0x40});
    return bytes;
}

/// Two channels, with a prediction in the first one. The checksums are wrong, but the fuzz target
/// doesn't look at them.
std::vector<std::byte> small_flac() {
    constexpr std::array<std::uint8_t, 62> bytes{
        'f',  'L',  'a',  'C',  0x80, 0,    0,    34,   0, 4, 0, 4, 0, 0,
        0,    0,    0,    0,    0x0A, 0xC4, 0x42, 0xF0, 0, 0, 0, 0, 0, 0,
        0,    0,    0,    0,    0,    0,    0,    0,    0, 0, 0, 0, 0, 0, // The block.
        0xFF, 0xF8, 0x60, 0x10, 0,    3,    0,                            // Four frames.
        0x12, 0,    5,    0,    0x38, // One value of 16 bits, then three residuals.
        0,    0,    7,                // Always the same value.
        0,    0,    0,    0,    0};
    std::vector<std::byte> result;
    for (const auto byte : bytes) {
        result.push_back(static_cast<std::byte>(byte));
    }
    return result;
}

/// Two samples of a few values, as FastTracker or as SunVox stores them.
std::vector<std::byte> small_xi(bool from_sunvox) {
    constexpr std::uint32_t sound = 16;
    std::vector<std::byte> bytes(298 + 2 * (40 + sound), std::byte{1});
    const std::string signature = "Extended Instrument: ";
    for (std::size_t i = 0; i < signature.size(); ++i) {
        bytes[i] = static_cast<std::byte>(signature[i]);
    }
    tracker::tests::put(bytes, 64, from_sunvox ? 0x5050U : 0x0102U, 2);
    tracker::tests::put(bytes, 296, 2U, 2);
    for (std::size_t i = 0; i < 2; ++i) {
        tracker::tests::put(bytes, 298 + i * 40, sound, 4);
        tracker::tests::put(bytes, 298 + i * 40 + 4, 4U, 4);
        tracker::tests::put(bytes, 298 + i * 40 + 8, 8U, 4);
        tracker::tests::put(bytes, 298 + i * 40 + 14, i == 0 ? 0x11U : 0x22U, 1);
    }
    return bytes;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 7) {
        std::fputs("usage: make_seeds <folder for songs> <folder for projects> "
                   "<folder for sounds> <folder for themes> <folder for MIDI files> "
                   "<folder for XM and MOD files>\n",
                   stderr);
        return 2;
    }
    const std::filesystem::path folder(argv[1]);
    const std::filesystem::path projects(argv[2]);
    bool ok = write(folder / "song", tracker::tests::small_song()) &&
              write(folder / "module", tracker::tests::small_module()) &&
              write_projects(projects, "example", tracker::tests::project_v1()) &&
              write_both(projects, "example-module",
                         tracker::formats::write_module(*tracker::tests::project_v1().modules[2]));
    for (const auto& song : tracker::tests::all_songs()) {
        ok = write(folder / song.name, tracker::tests::write_sunvox(song.project)) &&
             write_projects(projects, song.name, song.project) && ok;
    }
    const std::filesystem::path sounds(argv[3]);
    for (const auto& [format, channels, bits] :
         {std::array{1U, 1U, 8U}, std::array{1U, 2U, 16U}, std::array{1U, 3U, 24U},
          std::array{3U, 2U, 32U}, std::array{3U, 1U, 64U}, std::array{0xFFFEU, 2U, 32U}}) {
        ok = write(sounds / (std::to_string(format) + "-" + std::to_string(bits)),
                   small_wav(format, channels, bits)) &&
             ok;
    }
    ok = write(sounds / "aiff-16", small_aiff("", 16)) && ok;
    ok = write(sounds / "aiff-24", small_aiff("", 24)) && ok;
    ok = write(sounds / "aifc-sowt", small_aiff("sowt", 16)) && ok;
    ok = write(sounds / "aifc-fl32", small_aiff("fl32", 32)) && ok;
    ok = write(sounds / "flac", small_flac()) && ok;
    for (const char* name : {"tones.ogg", "surround.ogg", "tones.mp3"}) {
        const auto file =
            tracker::formats::read_file(std::filesystem::path(TRACKER_TEST_DATA) / name);
        ok = file.error.empty() && write(sounds / name, file.bytes) && ok;
    }
    ok = write(sounds / "raw", std::vector<std::byte>(64, std::byte{2})) && ok;
    ok = write(sounds / "xi", small_xi(false)) && ok;
    ok = write(sounds / "xi-sunvox", small_xi(true)) && ok;
    for (std::size_t i = 0; i < tracker::app::theme_count; ++i) {
        const auto base = static_cast<tracker::app::ThemeBase>(i);
        std::ofstream file(std::filesystem::path(argv[4]) / tracker::app::info(base).id,
                           std::ios::binary);
        file << tracker::app::write_theme(base, tracker::app::original(base));
        ok = file.good() && ok;
    }
    tracker::formats::MidiFile midi;
    midi.length = 7680;
    midi.tempos = {{0, 500'000}, {1000, 400'000}};
    midi.time_signature = tracker::formats::MidiTimeSignature{3, 2};
    midi.tracks = {{"Song", {}},
                   {"Lead",
                    {{0, 0xC0, 0, 5, 0},
                     {0, 0xB0, 0, 7, 90},
                     {0, 0x90, 0, 60, 100},
                     {100, 0xB0, 0, 64, 127},
                     {480, 0x80, 0, 60, 0},
                     {500, 0xB0, 0, 64, 0},
                     {900, 0xE0, 0, 0, 80}}},
                   {"Drums", {{240, 0x90, 9, 36, 100}, {300, 0x90, 9, 36, 0}}}};
    auto bytes = tracker::formats::write_midi(midi);
    ok = write(std::filesystem::path(argv[5]) / "notes", bytes) && ok;
    bytes[12] = std::byte{0xE7}; // 25 frames in a second.
    bytes[13] = std::byte{40};
    ok = write(std::filesystem::path(argv[5]) / "frames", bytes) && ok;
    // A bit of everything, with short patterns.
    std::vector<tracker::formats::XmCell> cells;
    for (std::uint8_t i = 0; i < 0x22; ++i) {
        const auto note = static_cast<std::uint8_t>(i % 3 == 0 ? 49 + i : 0);
        const auto column = static_cast<std::uint8_t>(i * 7 + 0x10);
        cells.push_back({note, static_cast<std::uint8_t>(i % 3), column, i, 0x12});
        cells.push_back({note, 1, 0, 0xE, static_cast<std::uint8_t>(i * 8)});
    }
    auto song = tracker::tests::small_xm(2, 0x22, cells);
    const std::filesystem::path xm(argv[6]);
    ok = write(xm / "xm", tracker::tests::write_xm(song)) && ok;
    for (auto& cell : song.patterns[0].cells) {
        cell.effect &= 0x0FU;
        cell.volume = 0;
    }
    song.channels = 1;
    ok = write(xm / "mod", tracker::tests::write_mod(song, "1CHN")) && ok;
    return ok ? 0 : 1;
}
