#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tracker::formats {

/// A parsed JSON value. It points into the text it was parsed from.
struct JsonValue {
    enum class Kind { null, boolean, number, string, array, object };

    Kind kind = Kind::null;
    std::string_view source;         ///< The value as written, without surrounding spaces.
    std::string name;                ///< For a member of an object.
    std::vector<JsonValue> children; ///< Elements or members, in their order.

    /// Nullopt unless this is a number written without a fraction or exponent, and it fits.
    [[nodiscard]] std::optional<std::int64_t> as_integer() const noexcept;
    /// Nullopt unless this is a string.
    [[nodiscard]] std::optional<std::string> as_string() const;
};

struct JsonLimits {
    static constexpr std::size_t depth = 64;
    static constexpr std::size_t values = std::size_t{1} << 23U;
};

struct JsonResult {
    std::optional<JsonValue> value;
    std::string error; ///< Says where, if there is no value.
};

/// Parses strict JSON in UTF-8. Objects with two members of the same name are rejected.
[[nodiscard]] JsonResult parse_json(std::string_view text);

/// Appends a quoted string. The text must be valid UTF-8.
void append_json_string(std::string& out, std::string_view text);

[[nodiscard]] bool is_utf8(std::string_view text) noexcept;

} // namespace tracker::formats
