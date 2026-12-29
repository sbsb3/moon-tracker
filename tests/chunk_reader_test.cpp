#include "formats/chunk_reader.h"
#include "tests/sunvox_builder.h"

#include <doctest/doctest.h>

using tracker::formats::ChunkReader;
using tracker::tests::SunvoxBuilder;

TEST_CASE("chunks are split with their offsets") {
    SunvoxBuilder b;
    b.chunk("SVOX").bytes("ABCD", {1, 2, 3});
    ChunkReader reader(b.file());
    const auto first = reader.next();
    REQUIRE(first);
    CHECK(first->id == tracker::core::ChunkId{'S', 'V', 'O', 'X'});
    CHECK(first->data.empty());
    const auto second = reader.next();
    REQUIRE(second);
    CHECK(second->offset == 8);
    CHECK(second->data.size() == 3);
    CHECK_FALSE(reader.next());
    CHECK_FALSE(reader.truncated());
}

TEST_CASE("a chunk that is cut short ends the file") {
    SunvoxBuilder b;
    b.chunk("SVOX").header("ABCD", 0xFFFFFFFFU);
    ChunkReader reader(b.file());
    REQUIRE(reader.next());
    CHECK_FALSE(reader.next());
    CHECK(reader.truncated());
    CHECK(reader.offset() == 8);
    CHECK_FALSE(reader.next());
}

TEST_CASE("a partial header is a truncation") {
    auto file = SunvoxBuilder().chunk("SVOX").file();
    file.pop_back();
    ChunkReader reader(file);
    CHECK_FALSE(reader.next());
    CHECK(reader.truncated());
}
