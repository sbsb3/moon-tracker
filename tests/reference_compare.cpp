// Compares our engine with the archived one. `write` saves the test songs, the reference renderer
// turns them into WAV files, and `check` renders the same songs and compares. Both handle one part
// of the songs, so that several can run at the same time.

#include "engine/engine.h"
#include "formats/sunvox_import.h"
#include "tests/playback_songs.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

// The renders are identical with MSVC, Clang and GCC on x64. The margin covers compilers that round
// differently, and is far below one step of a 24-bit file.
constexpr float tolerance = 1.0e-8F;

std::vector<char> read_file(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), {}};
}

std::uint32_t read_u32(std::span<const char> bytes) {
    std::uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i) {
        value |= std::uint32_t{static_cast<unsigned char>(bytes[i])} << (8 * i);
    }
    return value;
}

/// The songs whose position leaves the remainder `part`.
std::vector<tracker::tests::NamedSong> songs_of_part(std::size_t part, std::size_t parts) {
    std::vector<tracker::tests::NamedSong> songs;
    std::size_t index = 0;
    for (auto& song : tracker::tests::playback_songs()) {
        if (index++ % parts == part) {
            songs.push_back(std::move(song));
        }
    }
    return songs;
}

int write_songs(const std::filesystem::path& folder, std::size_t part, std::size_t parts) {
    for (const auto& song : songs_of_part(part, parts)) {
        const auto bytes = tracker::tests::write_sunvox(song.project);
        std::ofstream stream(folder / (song.name + ".sunvox"), std::ios::binary);
        for (const auto byte : bytes) {
            stream.put(static_cast<char>(byte));
        }
        if (!stream) {
            std::fprintf(stderr, "can't write %s\n", song.name.c_str());
            return 1;
        }
    }
    return 0;
}

/// The archived engine seeds its generator for every pattern it creates, draws 17 numbers for the
/// first one's icon, and then fills the noise table. So this holds for songs with one pattern.
std::uint32_t reference_seed() {
    std::uint32_t seed = 0;
    for (int i = 0; i < 17; ++i) {
        seed = seed * 1103515245U + 12345U;
    }
    return seed;
}

/// `path` has no extension.
bool check_song(const std::filesystem::path& path) {
    const auto name = path.filename().string();
    const auto file = read_file(path.string() + ".sunvox");
    const auto song = tracker::formats::import_sunvox(std::as_bytes(std::span(file)));
    const auto wav = read_file(path.string() + ".wav");
    constexpr std::size_t header_size = 44;
    if (!song.value || wav.size() <= header_size) {
        std::fprintf(stderr, "%s: files are missing\n", name.c_str());
        return false;
    }
    const auto samples = std::span(wav).subspan(header_size);
    const std::size_t frames = samples.size() / 8;

    tracker::engine::Engine engine(std::make_shared<const tracker::core::Project>(*song.value),
                                   {.sample_rate = read_u32(std::span(wav).subspan(24)),
                                    .smoothing = false,
                                    .seed = reference_seed()});
    if (engine.song_frames() != frames) {
        std::fprintf(stderr, "%s: %llu frames instead of %llu\n", name.c_str(),
                     static_cast<unsigned long long>(engine.song_frames()),
                     static_cast<unsigned long long>(frames));
        return false;
    }
    std::vector<float> left(frames);
    std::vector<float> right(frames);
    engine.start();
    engine.render(left, right);

    float largest = 0.0F;
    std::size_t first = frames;
    std::size_t count = 0;
    for (std::size_t i = 0; i < frames; ++i) {
        const auto expected_left = std::bit_cast<float>(read_u32(samples.subspan(i * 8)));
        const auto expected_right = std::bit_cast<float>(read_u32(samples.subspan(i * 8 + 4)));
        const float difference =
            std::max(std::fabs(left[i] - expected_left), std::fabs(right[i] - expected_right));
        if (!(difference <= tolerance)) {
            first = std::min(first, i);
            ++count;
        }
        largest = std::max(largest, difference);
    }
    std::printf("%s: %llu frames, largest difference %g", name.c_str(),
                static_cast<unsigned long long>(frames), static_cast<double>(largest));
    if (first < frames) {
        std::printf(", too large in %llu frames from %llu", static_cast<unsigned long long>(count),
                    static_cast<unsigned long long>(first));
    }
    std::puts("");
    return first == frames;
}

int check_songs(const std::filesystem::path& folder, std::size_t part, std::size_t parts) {
    bool ok = true;
    for (const auto& song : songs_of_part(part, parts)) {
        ok = check_song(folder / song.name) && ok;
    }
    // The archive's own song, if the script has put it there.
    if (std::filesystem::exists(folder / "tune.sunvox")) {
        ok = check_song(folder / "tune") && ok;
    }
    return ok ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    const std::string command = argc == 5 ? argv[1] : "";
    try {
        const std::size_t part = argc == 5 ? std::stoul(argv[3]) : 0;
        const std::size_t parts = argc == 5 ? std::stoul(argv[4]) : 0;
        if (command == "write" && part < parts) {
            return write_songs(argv[2], part, parts);
        }
        if (command == "check" && part < parts) {
            return check_songs(argv[2], part, parts);
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "error: %s\n", error.what());
        return 1;
    }
    std::fputs("usage: tracker_reference_compare write|check FOLDER PART PARTS\n", stderr);
    return 2;
}
