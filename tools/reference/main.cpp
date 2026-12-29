// Renders a .sunvox file to WAV with the archived SunVox 1.3b engine.

#include "sound/sound.h"
#include "sunvox_engine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// Defined in sunvox_engine.cpp but not declared in its header.
void sunvox_select_current_playing_patterns(int first_sorted_pat, sunvox_engine* s);

namespace {

constexpr int channel_count = 2;
constexpr unsigned long block_frames = 32768;   // As in the archive's exporter.
constexpr unsigned long max_frames = 100000000; // Keeps the buffer within a 32-bit process.

sunvox_engine engine;

int usage() {
    std::fprintf(stderr, "usage: reference_renderer [--rate HZ] INPUT.sunvox OUTPUT.wav\n"
                         "Writes 32-bit float stereo. Open trusted files only: the archived loader "
                         "doesn't check its input.\n");
    return 2;
}

bool is_song(const char* path) {
    std::FILE* file = std::fopen(path, "rb");
    if (!file) {
        return false;
    }
    char id[4] = {};
    const bool ok = std::fread(id, 1, 4, file) == 4 && std::memcmp(id, "SVOX", 4) == 0;
    std::fclose(file);
    return ok;
}

void put_u16(std::FILE* file, unsigned value) {
    std::fputc(static_cast<int>(value & 0xFFU), file);
    std::fputc(static_cast<int>(value >> 8U & 0xFFU), file);
}

void put_u32(std::FILE* file, unsigned long value) {
    put_u16(file, static_cast<unsigned>(value & 0xFFFFUL));
    put_u16(file, static_cast<unsigned>(value >> 16U));
}

bool write_wav(const char* path, const std::vector<float>& samples, unsigned rate) {
    std::FILE* file = std::fopen(path, "wb");
    if (!file) {
        return false;
    }
    const auto data_size = static_cast<unsigned long>(samples.size() * 4);
    std::fputs("RIFF", file);
    put_u32(file, 36 + data_size);
    std::fputs("WAVEfmt ", file);
    put_u32(file, 16);
    put_u16(file, 3); // 32-bit float
    put_u16(file, channel_count);
    put_u32(file, rate);
    put_u32(file, rate * channel_count * 4);
    put_u16(file, channel_count * 4);
    put_u16(file, 32);
    std::fputs("data", file);
    put_u32(file, data_size);
    std::fwrite(samples.data(), 4, samples.size(), file); // The target is x86: little-endian.
    const bool ok = std::ferror(file) == 0;
    return std::fclose(file) == 0 && ok;
}

// Follows the start-up steps of the archive's sunvox_export_to_wav. That function can't be used:
// it ends by waiting for an audio thread to handle the stop command, and there is none here.
void start_from_beginning() {
    engine.tick_counter = (((engine.net->sampling_freq * 60) << 8) / engine.bpm) / 24;
    engine.time_counter = 0;
    sunvox_sort_patterns(&engine);
    sunvox_select_current_playing_patterns(0, &engine);
    for (int i = 0; i < MAX_PLAYING_PATS; ++i) {
        clean_std_effects_for_playing_pattern(i, &engine);
    }
    engine.time_counter--;
    sunvox_note play = {};
    play.note = NOTECMD_PLAY;
    sunvox_send_user_command(&play, 0, &engine);
    engine.single_pattern_play = -1;
}

} // namespace

int main(int argc, char** argv) {
    int rate = 44100;
    int next = 1;
    if (argc > 2 && std::string(argv[1]) == "--rate") {
        rate = std::atoi(argv[2]);
        next = 3;
    }
    if (argc - next != 2 || rate < 8000 || rate > 192000) {
        return usage();
    }
    const char* input = argv[next];
    const char* output = argv[next + 1];
    if (!is_song(input)) {
        std::fprintf(stderr, "reference_renderer: %s is not a readable .sunvox file\n", input);
        return 1;
    }

    // The engine takes its sample rate from here.
    g_snd.freq = rate;

    sunvox_engine_init(0, &engine);
    sunvox_load_song(input, &engine);
    const unsigned long frames = sunvox_get_song_length(&engine);
    if (frames == 0 || frames > max_frames) {
        std::fprintf(stderr, "reference_renderer: unsupported song length: %lu frames\n", frames);
        return 1;
    }

    std::vector<float> samples(frames * channel_count);
    start_from_beginning();
    for (unsigned long done = 0; done < frames;) {
        const unsigned long count = std::min(block_frames, frames - done);
        sunvox_render_piece_of_sound(1, &samples[done * channel_count], static_cast<int>(count),
                                     channel_count, rate, 0, &engine);
        done += count;
    }

    float peak = 0.0F;
    for (const float sample : samples) {
        if (!std::isfinite(sample)) {
            std::fprintf(stderr, "reference_renderer: the render has invalid samples\n");
            return 1;
        }
        peak = std::max(peak, std::fabs(sample));
    }
    if (peak == 0.0F) {
        std::fprintf(stderr, "reference_renderer: the render is silent\n");
        return 1;
    }
    if (!write_wav(output, samples, static_cast<unsigned>(rate))) {
        std::fprintf(stderr, "reference_renderer: cannot write %s\n", output);
        return 1;
    }
    std::printf("%lu frames at %d Hz, peak %.6f\n", frames, rate, peak);
    return 0;
}
