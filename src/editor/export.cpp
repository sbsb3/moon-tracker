#include "editor/export.h"

#include "editor/document.h"
#include "engine/engine.h"
#include "formats/wav_writer.h"

#include <algorithm>
#include <exception>
#include <format>
#include <fstream>
#include <span>
#include <system_error>
#include <utility>
#include <vector>

namespace tracker::editor {

namespace {

/// Each has a file open all the time, and systems limit these.
constexpr std::size_t max_files = 128;

std::filesystem::path part_of(const std::filesystem::path& path) {
    auto part = path;
    part += ".part";
    return part;
}

struct Stem {
    std::ofstream out;
    std::vector<float> left;
    std::vector<float> right;
};

} // namespace

std::vector<ExportFile> export_files(const core::Project& project,
                                     const std::filesystem::path& path, bool split) {
    if (!split) {
        return {{path, 0}};
    }
    std::vector<ExportFile> files;
    if (!project.has_module(0)) {
        return files;
    }
    for (const auto input : project.modules[0]->inputs) {
        const auto slot = static_cast<std::size_t>(std::max(input, 0));
        if (input <= 0 || !project.has_module(input) ||
            std::ranges::find(files, slot, &ExportFile::module) != files.end()) {
            continue;
        }
        auto name = path.stem();
        name += std::format(" {:02X} ", slot);
        name += file_name(project.modules[slot]->name, "module");
        name += path.extension();
        files.push_back({path.parent_path() / name, slot});
    }
    std::ranges::sort(files, {}, &ExportFile::module);
    return files;
}

Export::Export(std::shared_ptr<const core::Project> project, const std::filesystem::path& path,
               const ExportSettings& settings)
    : files_(export_files(*project, path, settings.split)),
      thread_([this, project = std::move(project), settings] { run(project, settings); }) {}

Export::~Export() {
    cancel();
    thread_.join();
}

void Export::run(const std::shared_ptr<const core::Project>& project,
                 const ExportSettings& settings) {
    try {
        error_ = write(project, settings);
    } catch (const std::exception& exception) {
        error_ = exception.what();
    }
    if (!error_.empty()) {
        for (const auto& file : files_) {
            std::error_code ignored;
            std::filesystem::remove(part_of(file.path), ignored);
        }
    }
    finished_ = true;
}

std::string Export::write(const std::shared_ptr<const core::Project>& project,
                          const ExportSettings& settings) {
    if (files_.empty()) {
        return "no module is linked to the output";
    }
    if (files_.size() > max_files) {
        return std::format("more than {} modules are linked to the output", max_files);
    }
    std::error_code failure;
    if (settings.split) {
        for (const auto& file : files_) {
            if (std::filesystem::exists(file.path, failure)) {
                return to_utf8(file.path.filename()) + " exists already. Choose another name.";
            }
        }
    }
    if (auto error = render(project, settings); !error.empty()) {
        return error;
    }
    for (const auto& file : files_) {
        std::filesystem::rename(part_of(file.path), file.path, failure);
        if (failure) {
            return "can't write the file: " + failure.message();
        }
    }
    return {};
}

std::string Export::render(const std::shared_ptr<const core::Project>& project,
                           const ExportSettings& settings) {
    constexpr std::size_t block_frames = 4096;
    engine::Engine engine(project, {.sample_rate = settings.sample_rate});
    const auto rate = engine.sample_rate();
    const auto length = engine.song_length();
    const auto song = length.frames;
    if (song == 0) {
        return "the song has no patterns";
    }
    const auto frames =
        song + static_cast<std::uint64_t>(std::clamp(settings.tail_seconds, 0.0, 60.0) * rate);
    if (frames > formats::max_wav_frames) {
        return "the song is too long for a WAV file";
    }
    std::vector<Stem> outputs(files_.size());
    for (std::size_t i = 0; i < outputs.size(); ++i) {
        auto& output = outputs[i];
        output.out.open(part_of(files_[i].path), std::ios::binary);
        formats::write_wav_header(output.out, rate, frames);
        output.left.resize(block_frames);
        output.right.resize(block_frames);
    }
    std::vector<engine::Engine::Stem> stems(settings.split ? outputs.size() : 0);
    std::vector<float> left(block_frames);
    std::vector<float> right(block_frames);
    engine.start();
    for (std::uint64_t done = 0; done < frames;) {
        if (cancelled_) {
            return "cancelled";
        }
        if (done == song && length.repeats) {
            engine.stop(); // It would never end.
        }
        const auto end = done < song ? song : frames;
        const auto count =
            static_cast<std::size_t>(std::min<std::uint64_t>(block_frames, end - done));
        for (std::size_t i = 0; i < stems.size(); ++i) {
            stems[i] = {files_[i].module, std::span(outputs[i].left).first(count),
                        std::span(outputs[i].right).first(count)};
        }
        engine.render(std::span(left).first(count), std::span(right).first(count), stems);
        for (auto& output : outputs) {
            formats::write_wav_samples(
                output.out, std::span(settings.split ? output.left : left).first(count),
                std::span(settings.split ? output.right : right).first(count));
            if (!output.out) {
                return "can't write the file";
            }
        }
        done += count;
        progress_ = static_cast<float>(static_cast<double>(done) / static_cast<double>(frames));
    }
    for (auto& output : outputs) {
        output.out.close();
        if (!output.out) {
            return "can't write the file";
        }
    }
    return {};
}

} // namespace tracker::editor
