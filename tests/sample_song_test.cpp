// Loads the archive's own song. Built only when the archive is checked out.

#include "formats/sunvox_import.h"

#include <doctest/doctest.h>

#include <array>
#include <fstream>
#include <iterator>
#include <span>
#include <string>

TEST_CASE("the archive's sample song loads completely") {
    std::ifstream stream(TRACKER_SAMPLE_SONG, std::ios::binary);
    const std::string file{std::istreambuf_iterator<char>(stream), {}};
    REQUIRE(file.size() == 64508);

    const auto result = tracker::formats::import_sunvox(std::as_bytes(std::span(file)));
    REQUIRE(result.value);
    CHECK(result.issues.empty());
    const auto& song = *result.value;
    CHECK(song.version == 1);
    CHECK(song.bpm == 125);
    CHECK(song.ticks_per_line == 6);
    CHECK(song.global_volume == 170);
    CHECK(song.foreign.empty());

    REQUIRE(song.patterns.size() == 16);
    const auto* pattern = song.pattern_for_slot(0);
    REQUIRE(pattern);
    CHECK(pattern->tracks == 8);
    CHECK(pattern->lines == 64);
    CHECK(pattern->events.size() == 512);
    CHECK(pattern->event_at(0, 0).note == 15);
    CHECK(pattern->event_at(0, 0).module == 2);

    constexpr std::array<const char*, 7> types{"",        "Generator",    "Echo",   "Generator",
                                               "Sampler", "SpectraVoice", "Sampler"};
    REQUIRE(song.modules.size() == types.size() + 1); // The last slot is empty.
    CHECK_FALSE(song.modules.back());
    for (std::size_t i = 0; i < types.size(); ++i) {
        REQUIRE(song.modules[i]);
        CHECK(song.modules[i]->type == types[i]);
    }
    CHECK(song.modules[0]->inputs == std::vector<std::int32_t>{2, 4, -1, -1});
    CHECK(song.modules[1]->controllers.size() == 8);
    CHECK(song.modules[4]->finetune == -52);
    CHECK(song.modules[4]->data_slots == 16);
    CHECK(song.modules[4]->data.size() == 3);
}
