// libFuzzer target for the project format. Inputs that aren't ZIP archives are used as the
// project.json of one, because a mutated archive rarely has correct checksums. Those that name the
// format of single modules become a module.json.

#include "engine/engine.h"
#include "formats/project_file.h"
#include "formats/zip.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    auto input = std::as_bytes(std::span(data, size));
    std::vector<std::byte> archive;
    if (!tracker::formats::is_project_file(input)) {
        tracker::formats::ZipWriter zip;
        const std::string_view text(reinterpret_cast<const char*>(data), size);
        const bool single = text.find("tracker-module") != std::string_view::npos;
        zip.add(single ? "module.json" : "project.json", input);
        archive = zip.finish();
        input = archive;
    }
    if (const auto module = tracker::formats::read_module(input);
        module.value && !tracker::formats::write_module(*module.value).error.empty()) {
        std::abort();
    }
    auto project = tracker::formats::read_project(input);
    if (!project.value) {
        return 0;
    }
    // Whatever can be read can be saved without loss; write_project() checks that.
    if (!tracker::formats::write_project(*project.value).error.empty()) {
        std::abort();
    }
    tracker::engine::Engine engine(
        std::make_shared<const tracker::core::Project>(std::move(*project.value)),
        {.sample_rate = 8000, .loop = true});
    std::array<float, 500> left{};
    std::array<float, 500> right{};
    engine.start();
    engine.render(left, right);
    for (std::size_t i = 0; i < left.size(); ++i) {
        if (!std::isfinite(left[i]) || !std::isfinite(right[i])) {
            std::abort();
        }
    }
    return 0;
}
