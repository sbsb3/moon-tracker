#include "formats/json.h"

#include <doctest/doctest.h>

#include <ostream> // doctest prints strings with it.
#include <string>

using namespace tracker::formats;

TEST_CASE("JSON values are parsed") {
    const std::string text =
        " {\"a\": [1, -20, 1.5, 1e2, 9223372036854775808], \"\\u0062\": "
        "\"x\\n\\u00e4\\ud83d\\ude00\\/\","
        "\n\"c\": {\"d\": null, \"e\": [ ], \"f\": {}}, \"g\": true, \"h\": false} ";
    const auto result = parse_json(text);
    REQUIRE(result.value);
    const auto& members = result.value->children;
    REQUIRE(members.size() == 5);
    const auto& numbers = members[0].children;
    REQUIRE(numbers.size() == 5);
    CHECK(numbers[0].as_integer() == 1);
    CHECK(numbers[1].as_integer() == -20);
    CHECK_FALSE(numbers[2].as_integer());
    CHECK_FALSE(numbers[3].as_integer());
    CHECK_FALSE(numbers[4].as_integer());
    CHECK_FALSE(numbers[0].as_string());
    CHECK(members[1].name == "b");
    CHECK(members[1].as_string() == "x\n\u00E4\U0001F600/");
    CHECK_FALSE(members[1].as_integer());
    CHECK(members[2].source == "{\"d\": null, \"e\": [ ], \"f\": {}}");
    CHECK(members[2].children[0].kind == JsonValue::Kind::null);
    CHECK(members[4].kind == JsonValue::Kind::boolean);
}

TEST_CASE("bad JSON is rejected") {
    for (const char* text : {"",
                             " ",
                             "{",
                             "[",
                             "[1",
                             "[1,",
                             "[1,]",
                             "[1 2]",
                             "{\"a\"}",
                             "{\"a\":}",
                             "{\"a\":1,}",
                             "{a:1}",
                             "{\"a\":1,\"\\u0061\":2}",
                             "01",
                             "-",
                             "+1",
                             "1.",
                             ".5",
                             "1e",
                             "nul",
                             "NaN",
                             "'a'",
                             "\"",
                             "\"a",
                             "\"\\",
                             "\"\\\"",
                             "\"\\x\"",
                             "\"\\u12\"",
                             "\"\\u12g4\"",
                             "\"\\ud800\"",
                             "\"\\ud800\\u0041\"",
                             "\"\\udc00\"",
                             "\"\t\"",
                             "1 2",
                             "[]]",
                             "\"\xFF\"",
                             "// 1\n1"}) {
        CAPTURE(text);
        const auto result = parse_json(text);
        CHECK_FALSE(result.value);
        CHECK_FALSE(result.error.empty());
    }
    CHECK(parse_json("[1,\n2,\nx]").error == "unexpected character in line 3");
    CHECK(parse_json(std::string(60, '[') + std::string(60, ']')).value);
    CHECK_FALSE(parse_json(std::string(100000, '[')).value);
}

TEST_CASE("strings survive writing and parsing") {
    std::string text = "\"\\/ \u00E4\U0001F600\x7F";
    for (char c = 0; c < 0x20; ++c) {
        text.push_back(c);
    }
    std::string json;
    append_json_string(json, text);
    const auto result = parse_json(json);
    REQUIRE(result.value);
    CHECK(result.value->as_string() == text);
}

TEST_CASE("UTF-8 is recognised") {
    for (const char* text : {"", "a", "\xC2\x80", "\xED\x9F\xBF", "\xF4\x8F\xBF\xBF"}) {
        CHECK(is_utf8(text));
    }
    for (const char* text : {"\x80", "\xC1\xBF", "\xC2",
                             "\xC2"
                             "a",
                             "\xE0\x9F\xBF", "\xED\xA0\x80", "\xF0\x8F\xBF\xBF", "\xF4\x90\x80\x80",
                             "\xF5\x80\x80\x80"}) {
        CHECK_FALSE(is_utf8(text));
    }
}
