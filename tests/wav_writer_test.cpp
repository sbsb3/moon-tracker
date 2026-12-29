#include "formats/wav_writer.h"

#include <doctest/doctest.h>

#include <array>
#include <sstream>
#include <string>

TEST_CASE("WAV files have a correct header and interleaved samples") {
    std::ostringstream stream;
    tracker::formats::write_wav_header(stream, 48000, 2);
    const std::array<float, 2> left{1.0F, -2.0F};
    const std::array<float, 2> right{0.5F, 0.0F};
    tracker::formats::write_wav_samples(stream, left, right);

    using namespace std::string_literals;
    const auto expected = "RIFF\x34\0\0\0WAVEfmt \x10\0\0\0\x03\0\x02\0"
                          "\x80\xBB\0\0\0\xDC\x05\0\x08\0\x20\0"
                          "data\x10\0\0\0"
                          "\0\0\x80\x3F\0\0\0\x3F\0\0\0\xC0\0\0\0\0"s;
    CHECK(stream.str() == expected);
}
