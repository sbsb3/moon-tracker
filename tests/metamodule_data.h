#pragma once

#include "core/metamodule.h"
#include "tests/song_writer.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace tracker::tests {

/// Bits of a MetaModule's options, as SunVox stores them: byte, then bit.
enum class InnerOption : std::uint8_t {
    arpeggiator = 0x10,
    apply_velocity = 0x20,
    no_event_output = 0x30,
    auto_tempo = 0x42,
    ignore_jumps = 0x43,
    jump_to_release = 0x44,
};

struct InnerController {
    int module = 0;
    int controller = 1; ///< 1-based.
    std::string name{};
};

/// The data of a MetaModule that contains a song.
inline std::vector<core::ModuleData> metamodule_data(const core::Project& song,
                                                     std::vector<InnerOption> options = {},
                                                     std::vector<InnerController> users = {}) {
    std::vector<std::byte> mapping(core::metamodule::max_user_controllers * 4);
    std::vector<std::byte> bits(8);
    bits[0] = static_cast<std::byte>(users.size());
    for (const auto option : options) {
        const auto place = static_cast<unsigned>(option);
        bits[place >> 4U] |= std::byte{1} << (place & 15U);
    }
    std::vector<core::ModuleData> data;
    data.push_back({0, write_sunvox(song), std::nullopt, std::nullopt});
    for (std::size_t i = 0; i < users.size(); ++i) {
        mapping[i * 4] = static_cast<std::byte>(users[i].module);
        mapping[i * 4 + 2] = static_cast<std::byte>(users[i].controller - 1);
    }
    data.push_back({1, std::move(mapping), std::nullopt, std::nullopt});
    data.push_back({2, std::move(bits), std::nullopt, std::nullopt});
    for (std::size_t i = 0; i < users.size(); ++i) {
        if (!users[i].name.empty()) {
            std::vector<std::byte> name;
            for (const char c : users[i].name) {
                name.push_back(static_cast<std::byte>(c));
            }
            name.push_back(std::byte{0});
            data.push_back(
                {static_cast<std::uint32_t>(8 + i), std::move(name), std::nullopt, std::nullopt});
        }
    }
    return data;
}

/// Controllers: volume, input module, play patterns, BPM, ticks per line, and those of users.
inline core::Module make_metamodule(const core::Project& song,
                                    std::vector<std::int32_t> controllers,
                                    std::vector<InnerOption> options = {},
                                    std::vector<InnerController> users = {},
                                    std::vector<std::int32_t> inputs = {}) {
    auto module = make_module("MetaModule", 0x08, std::move(controllers), std::move(inputs));
    module.data = metamodule_data(song, options, std::move(users));
    return module;
}

} // namespace tracker::tests
