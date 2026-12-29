#pragma once

#include "core/project.h"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace tracker::tests {

/// A file of tests/data. Those with sound were made with FFmpeg and libvorbis from sine waves.
inline std::vector<std::byte> read_test_file(const std::string& name) {
    std::ifstream file(std::filesystem::path(TRACKER_TEST_DATA) / name, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(file), {}};
    if (text.empty()) {
        throw std::runtime_error("can't read " + name);
    }
    std::vector<std::byte> bytes;
    for (const char c : text) {
        bytes.push_back(static_cast<std::byte>(c));
    }
    return bytes;
}

/// The data of a Vorbis player with 0.3 seconds of stereo sound at 44100 Hz.
inline std::vector<core::ModuleData> vorbis_data() {
    return {{0, read_test_file("tones.ogg"), {}, {}}};
}

} // namespace tracker::tests
