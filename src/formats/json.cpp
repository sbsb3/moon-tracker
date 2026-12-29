#include "formats/json.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <utility>

namespace tracker::formats {
namespace {

bool is_digit(char c) noexcept { return c >= '0' && c <= '9'; }

void append_utf8(std::string& out, std::uint32_t code) {
    const auto put = [&](std::uint32_t byte) {
        out.push_back(static_cast<char>(static_cast<unsigned char>(byte)));
    };
    if (code < 0x80) {
        put(code);
    } else if (code < 0x800) {
        put(0xC0U | code >> 6U);
        put(0x80U | (code & 0x3FU));
    } else if (code < 0x10000) {
        put(0xE0U | code >> 12U);
        put(0x80U | (code >> 6U & 0x3FU));
        put(0x80U | (code & 0x3FU));
    } else {
        put(0xF0U | code >> 18U);
        put(0x80U | (code >> 12U & 0x3FU));
        put(0x80U | (code >> 6U & 0x3FU));
        put(0x80U | (code & 0x3FU));
    }
}

/// Reads four hexadecimal digits at the start of `text`.
std::optional<std::uint32_t> read_code_unit(std::string_view text) noexcept {
    std::uint32_t value = 0;
    if (text.size() < 4) {
        return std::nullopt;
    }
    const auto result = std::from_chars(text.data(), text.data() + 4, value, 16);
    return result.ptr == text.data() + 4 ? std::optional(value) : std::nullopt;
}

/// Decodes what is between the quotes. Nullopt for a bad escape or a control character.
std::optional<std::string> decode_string(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (static_cast<unsigned char>(text[i]) < 0x20) {
            return std::nullopt;
        }
        if (text[i] != '\\') {
            out.push_back(text[i]);
            continue;
        }
        if (++i == text.size()) {
            return std::nullopt;
        }
        constexpr std::string_view escapes = "\"\\/bfnrt";
        constexpr std::string_view meanings = "\"\\/\b\f\n\r\t";
        if (const auto escape = escapes.find(text[i]); escape != std::string_view::npos) {
            out.push_back(meanings[escape]);
            continue;
        }
        if (text[i] != 'u') {
            return std::nullopt;
        }
        auto code = read_code_unit(text.substr(i + 1));
        i += 4;
        if (code && *code >= 0xD800 && *code < 0xE000) {
            // A character outside the basic plane takes two escapes.
            const auto rest = text.substr(i + 1);
            const auto low =
                rest.starts_with("\\u") ? read_code_unit(rest.substr(2)) : std::nullopt;
            if (*code >= 0xDC00 || !low || *low < 0xDC00 || *low >= 0xE000) {
                return std::nullopt;
            }
            code = 0x10000U + ((*code - 0xD800U) << 10U) + (*low - 0xDC00U);
            i += 6;
        }
        if (!code) {
            return std::nullopt;
        }
        append_utf8(out, *code);
    }
    return out;
}

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    JsonResult run() {
        JsonValue value;
        if (parse_value(value, 0)) {
            skip_space();
            if (position_ == text_.size()) {
                return {std::move(value), {}};
            }
            fail("unexpected text after the end");
        }
        const auto before = text_.substr(0, std::min(position_, text_.size()));
        const auto line = 1 + std::ranges::count(before, '\n');
        return {std::nullopt, std::format("{} in line {}", error_, line)};
    }

private:
    bool fail(const char* error) {
        error_ = error;
        return false;
    }

    void skip_space() noexcept {
        while (position_ < text_.size() &&
               std::string_view(" \t\r\n").find(text_[position_]) != std::string_view::npos) {
            ++position_;
        }
    }

    /// Skips spaces, then takes the character if it comes next.
    bool take(char c) noexcept {
        skip_space();
        if (position_ < text_.size() && text_[position_] == c) {
            ++position_;
            return true;
        }
        return false;
    }

    bool parse_value(JsonValue& out, std::size_t depth) {
        if (depth > JsonLimits::depth) {
            return fail("too many nested values");
        }
        if (++values_ > JsonLimits::values) {
            return fail("too many values");
        }
        skip_space();
        if (position_ == text_.size()) {
            return fail("unexpected end");
        }
        const auto start = position_;
        const char c = text_[position_];
        bool ok = false;
        if (c == '{') {
            out.kind = JsonValue::Kind::object;
            ok = parse_object(out, depth);
        } else if (c == '[') {
            out.kind = JsonValue::Kind::array;
            ok = parse_array(out, depth);
        } else if (c == '"') {
            out.kind = JsonValue::Kind::string;
            ok = parse_string().has_value();
        } else if (c == '-' || is_digit(c)) {
            out.kind = JsonValue::Kind::number;
            ok = parse_number();
        } else {
            ok = parse_word(out);
        }
        out.source = text_.substr(start, position_ - start);
        return ok;
    }

    bool parse_word(JsonValue& out) {
        for (const std::string_view word : {"null", "true", "false"}) {
            if (text_.substr(position_).starts_with(word)) {
                out.kind = word == "null" ? JsonValue::Kind::null : JsonValue::Kind::boolean;
                position_ += word.size();
                return true;
            }
        }
        return fail("unexpected character");
    }

    bool parse_digits() {
        const auto start = position_;
        while (position_ < text_.size() && is_digit(text_[position_])) {
            ++position_;
        }
        return position_ > start || fail("bad number");
    }

    bool parse_number() {
        const auto next_is = [&](std::string_view set) {
            return position_ < text_.size() && set.find(text_[position_]) != std::string_view::npos;
        };
        if (next_is("-")) {
            ++position_;
        }
        if (next_is("0")) {
            ++position_; // Nothing may follow a leading zero.
            if (next_is("0123456789")) {
                return fail("bad number");
            }
        } else if (!parse_digits()) {
            return false;
        }
        if (next_is(".")) {
            ++position_;
            if (!parse_digits()) {
                return false;
            }
        }
        if (next_is("eE")) {
            ++position_;
            if (next_is("+-")) {
                ++position_;
            }
            return parse_digits();
        }
        return true;
    }

    /// The decoded string that starts at the current position.
    std::optional<std::string> parse_string() {
        const auto start = ++position_;
        while (position_ < text_.size() && text_[position_] != '"') {
            position_ += text_[position_] == '\\' ? std::size_t{2} : std::size_t{1};
        }
        if (position_ >= text_.size()) {
            position_ = text_.size();
            fail("unfinished string");
            return std::nullopt;
        }
        auto decoded = decode_string(text_.substr(start, position_ - start));
        ++position_;
        if (!decoded) {
            fail("bad string");
        }
        return decoded;
    }

    bool parse_array(JsonValue& out, std::size_t depth) {
        ++position_;
        if (take(']')) {
            return true;
        }
        do {
            if (!parse_value(out.children.emplace_back(), depth + 1)) {
                return false;
            }
        } while (take(','));
        return take(']') || fail("expected ',' or ']'");
    }

    bool parse_object(JsonValue& out, std::size_t depth) {
        ++position_;
        if (take('}')) {
            return true;
        }
        do {
            skip_space();
            if (position_ == text_.size() || text_[position_] != '"') {
                return fail("expected a name");
            }
            auto name = parse_string();
            if (!name) {
                return false;
            }
            if (!take(':')) {
                return fail("expected ':'");
            }
            auto& member = out.children.emplace_back();
            member.name = std::move(*name);
            if (!parse_value(member, depth + 1)) {
                return false;
            }
        } while (take(','));
        if (!take('}')) {
            return fail("expected ',' or '}'");
        }
        std::vector<std::string_view> names;
        names.reserve(out.children.size());
        for (const auto& member : out.children) {
            names.push_back(member.name);
        }
        std::ranges::sort(names);
        return std::ranges::adjacent_find(names) == names.end() || fail("repeated name");
    }

    std::string_view text_;
    std::size_t position_ = 0;
    std::size_t values_ = 0;
    const char* error_ = "";
};

} // namespace

std::optional<std::int64_t> JsonValue::as_integer() const noexcept {
    std::int64_t value = 0;
    const auto* const end = source.data() + source.size();
    if (kind != Kind::number) {
        return std::nullopt;
    }
    const auto result = std::from_chars(source.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end ? std::optional(value) : std::nullopt;
}

std::optional<std::string> JsonValue::as_string() const {
    return kind == Kind::string ? decode_string(source.substr(1, source.size() - 2)) : std::nullopt;
}

JsonResult parse_json(std::string_view text) {
    if (!is_utf8(text)) {
        return {std::nullopt, "text that isn't UTF-8"};
    }
    return Parser(text).run();
}

void append_json_string(std::string& out, std::string_view text) {
    out.push_back('"');
    for (const char c : text) {
        const auto code = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\') {
            out.push_back('\\');
            out.push_back(c);
        } else if (code < 0x20 || code == 0x7F) {
            out += std::format("\\u{:04x}", code);
        } else {
            out.push_back(c);
        }
    }
    out.push_back('"');
}

bool is_utf8(std::string_view text) noexcept {
    for (std::size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i]);
        if (first < 0x80) {
            ++i;
            continue;
        }
        const std::size_t length = first >= 0xF0 ? 4 : first >= 0xE0 ? 3 : 2;
        if (first < 0xC2 || first > 0xF4 || text.size() - i < length) {
            return false;
        }
        std::uint32_t code = first & (0x7FU >> length);
        for (std::size_t j = 1; j < length; ++j) {
            const auto next = static_cast<unsigned char>(text[i + j]);
            if ((next & 0xC0U) != 0x80U) {
                return false;
            }
            code = code << 6U | (next & 0x3FU);
        }
        // Overlong forms, surrogates and values beyond Unicode.
        if ((length == 3 && code < 0x800) || (length == 4 && code < 0x10000) || code > 0x10FFFF ||
            (code >= 0xD800 && code < 0xE000)) {
            return false;
        }
        i += length;
    }
    return true;
}

} // namespace tracker::formats
