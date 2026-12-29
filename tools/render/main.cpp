// Renders a .sunvox song or a project to a WAV file.

#include "engine/engine.h"
#include "formats/file_io.h"
#include "formats/project_file.h"
#include "formats/wav_writer.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace {

constexpr std::size_t block_frames = 4096;

using tracker::engine::EngineConfig;

void print_error(const std::string& text) { std::fputs((text + "\n").c_str(), stderr); }

int usage() {
    print_error("usage: tracker_render [--rate HZ] [--seconds MAX] INPUT OUTPUT.wav\n"
                "The input is a .sunvox song or a project. "
                "Writes 32-bit float stereo, at 44100 Hz unless told otherwise.");
    return 2;
}

std::optional<std::uint32_t> parse_number(const std::string& text) {
    std::uint32_t value = 0;
    const auto* const end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end ? std::optional(value) : std::nullopt;
}

int render(const std::filesystem::path& input, const std::filesystem::path& output,
           const EngineConfig& config, std::optional<std::uint32_t> max_seconds) {
    const auto file = tracker::formats::read_file(input);
    if (!file.error.empty()) {
        print_error("error: " + file.error);
        return 1;
    }
    auto song = tracker::formats::read_song(file.bytes);
    for (const auto& issue : song.issues) {
        print_error("import: " + issue.message);
    }
    if (!song.value) {
        print_error("error: " + song.error);
        return 1;
    }

    tracker::engine::Engine engine(
        std::make_shared<const tracker::core::Project>(std::move(*song.value)), config);
    for (const auto& issue : engine.issues()) {
        print_error("engine: " + tracker::formats::printable(issue));
    }
    auto frames = engine.song_frames();
    if (max_seconds) {
        frames = std::min(frames, std::uint64_t{*max_seconds} * config.sample_rate);
    }
    if (frames == 0) {
        print_error("error: there is nothing to render");
        return 1;
    }
    if (frames > tracker::formats::max_wav_frames) {
        print_error("error: the song is too long for a WAV file; use --seconds");
        return 1;
    }

    std::ofstream out(output, std::ios::binary);
    tracker::formats::write_wav_header(out, config.sample_rate, frames);
    std::vector<float> left(block_frames);
    std::vector<float> right(block_frames);
    float peak = 0.0F;
    engine.start();
    for (std::uint64_t done = 0; done < frames && out;) {
        const auto count =
            static_cast<std::size_t>(std::min<std::uint64_t>(block_frames, frames - done));
        const auto left_block = std::span(left).first(count);
        const auto right_block = std::span(right).first(count);
        engine.render(left_block, right_block);
        tracker::formats::write_wav_samples(out, left_block, right_block);
        for (std::size_t i = 0; i < count; ++i) {
            peak = std::max({peak, std::fabs(left[i]), std::fabs(right[i])});
        }
        done += count;
    }
    out.close();
    if (!out) {
        print_error("error: can't write the output");
        return 1;
    }
    std::puts(
        std::format("{} frames at {} Hz, peak {:.6f}", frames, config.sample_rate, peak).c_str());
    return 0;
}

int run(std::span<const std::filesystem::path> arguments) {
    EngineConfig config;
    std::optional<std::uint32_t> max_seconds;
    while (arguments.size() > 2) {
        const auto value = parse_number(arguments[1].string());
        if (!value) {
            return usage();
        }
        if (arguments[0] == "--rate" && *value >= EngineConfig::min_sample_rate &&
            *value <= EngineConfig::max_sample_rate) {
            config.sample_rate = *value;
        } else if (arguments[0] == "--seconds") {
            max_seconds = value;
        } else {
            return usage();
        }
        arguments = arguments.subspan(2);
    }
    if (arguments.size() != 2) {
        return usage();
    }
    std::error_code ignored;
    if (std::filesystem::equivalent(arguments[0], arguments[1], ignored)) {
        print_error("error: the output would replace the input");
        return 1;
    }
    return render(arguments[0], arguments[1], config, max_seconds);
}

int run(const std::vector<std::filesystem::path>& arguments) {
    try {
        return run(std::span(arguments));
    } catch (const std::exception& error) {
        print_error(std::string("error: ") + error.what());
        return 1;
    }
}

} // namespace

#ifdef _MSC_VER
// Plain main would lose file names outside the system code page.
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    return run(std::vector<std::filesystem::path>(argv + std::min(argc, 1), argv + argc));
}
