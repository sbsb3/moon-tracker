// Measures how much of one processor core each module needs.

#include "modules/registry.h"
#include "tests/instrument_data.h"
#include "tests/ogg_data.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <format>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace {

using namespace tracker::modules;

constexpr std::uint32_t sample_rate = 48000;
constexpr std::uint32_t block_frames = 256;
constexpr std::uint32_t seconds = 5;
constexpr int runs = 5; ///< The fastest counts, because other programs only slow it down.
constexpr int voices = 8;

void load(Module& module, const std::vector<tracker::core::ModuleData>& data) {
    std::vector<DataBlock> blocks;
    for (const auto& block : data) {
        blocks.push_back({block.index, block.bytes});
    }
    std::vector<std::string> issues;
    module.load_data(blocks, issues);
}

/// A looped 16-bit stereo sample.
void load_sample(Module& module) {
    tracker::tests::InstrumentData instrument;
    tracker::tests::SampleData sample;
    sample.stereo = true;
    sample.frames = 40000;
    sample.loop = 1;
    sample.loop_length = 40000;
    instrument.samples = {sample};
    load(module, tracker::tests::instrument_data(instrument));
}

/// Renders with the default settings. Synths hold a chord, and effects get noise.
double measure(std::string_view type) {
    const auto module = create_from_sunvox_type(type);
    if (type == "Sampler") {
        load_sample(*module);
    }
    if (type == "Vorbis player") {
        load(*module, tracker::tests::vorbis_data());
        module->set_controller(5, 4); // As many voices as it has.
        module->set_controller(6, 1); // Repeat.
    }
    auto noise = std::make_shared<NoiseTable>();
    std::array<std::vector<float>, max_channels> input;
    std::array<std::vector<float>, max_channels> output;
    std::mt19937 generator(1);
    for (auto& value : *noise) {
        value = static_cast<std::int8_t>(static_cast<int>(generator() % 256) - 128);
    }
    for (std::size_t c = 0; c < max_channels; ++c) {
        output[c].resize(block_frames);
        for (std::uint32_t i = 0; i < block_frames; ++i) {
            input[c].push_back(static_cast<float>(generator() % 65536) / 65536.0F - 0.5F);
        }
    }
    module->prepare({.sample_rate = sample_rate,
                     .max_frames = block_frames,
                     .smoothing_frames = sample_rate / 200,
                     .noise = noise});
    std::vector<Event> chord;
    if (module->descriptor().accepts_notes) {
        const auto infos = module->controllers();
        for (std::size_t i = 0; i < infos.size(); ++i) {
            if (infos[i].id == "polyphony") {
                module->set_controller(i, voices);
            }
        }
        for (int i = 0; i < voices; ++i) {
            const std::int32_t key = 48 + i * 3;
            Event event;
            event.type = EventType::note_on;
            event.value = pitch_base - key * 256;
            event.velocity = max_velocity;
            event.note = static_cast<NoteId>(i) + 1;
            event.key = key;
            chord.push_back(event);
        }
    }
    double best = 0.0;
    for (int run = 0; run < runs; ++run) {
        const auto start = std::chrono::steady_clock::now();
        for (std::uint32_t done = 0; done < seconds * sample_rate; done += block_frames) {
            ProcessArgs args;
            args.frames = block_frames;
            args.inputs = {input[0].data(), input[1].data()};
            args.outputs = {output[0].data(), output[1].data()};
            // Some synths fade while a note is held, so the chord is struck twice a second.
            if (done % (sample_rate / 2) < block_frames) {
                args.events = chord;
            }
            static_cast<void>(module->process(args));
        }
        const std::chrono::duration<double> time = std::chrono::steady_clock::now() - start;
        best = run == 0 ? time.count() : std::min(best, time.count());
    }
    return best / seconds;
}

} // namespace

int main() {
    try {
        std::puts(std::format("Share of one core at {} Hz, in blocks of {} frames. Synths play {} "
                              "voices.",
                              sample_rate, block_frames, voices)
                      .c_str());
        for (const auto type : sunvox_types()) {
            std::puts(std::format("{:14}{:8.3f} %", type, measure(type) * 100.0).c_str());
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "error: %s\n", error.what());
        return 1;
    }
    return 0;
}
