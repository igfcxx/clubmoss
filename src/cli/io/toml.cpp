#include "cli/io/toml.hpp"

#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace clubmoss::cli {

namespace {

struct ParseFailure {
    std::size_t pos{};
    std::string message;
};

[[noreturn]] auto fail_at(const std::size_t pos, std::string message) -> void {
    throw ParseFailure{.pos = pos, .message = std::move(message)};
}

auto line_and_column(const std::string_view text, const std::size_t target) -> std::pair<std::size_t, std::size_t> {
    std::size_t line = 1;
    std::size_t column = 1;
    const std::size_t end = target < text.size() ? target : text.size();
    for (std::size_t i = 0; i < end; ++i) {
        if (text[i] == '\n') {
            ++line;
            column = 1;
        } else if (text[i] != '\r') {
            ++column;
        }
    }
    return {line, column};
}

auto is_bare_key_char(const char c) noexcept -> bool {
    return (c >= 'A' and c <= 'Z') or (c >= 'a' and c <= 'z') or (c >= '0' and c <= '9') or c == '_' or c == '-';
}

auto hex_value(const char c) noexcept -> int {
    if (c >= '0' and c <= '9') {
        return c - '0';
    }
    if (c >= 'a' and c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' and c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

auto append_utf8(std::string& out, const std::uint32_t codepoint) -> bool {
    if (codepoint <= 0x7FU) {
        out.push_back(static_cast<char>(codepoint));
    } else if (codepoint <= 0x7FFU) {
        out.push_back(static_cast<char>(0xC0U | (codepoint >> 6U)));
        out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
    } else if (codepoint <= 0xFFFFU) {
        if (codepoint >= 0xD800U and codepoint <= 0xDFFFU) {
            return false;
        }
        out.push_back(static_cast<char>(0xE0U | (codepoint >> 12U)));
        out.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
    } else if (codepoint <= 0x10FFFFU) {
        out.push_back(static_cast<char>(0xF0U | (codepoint >> 18U)));
        out.push_back(static_cast<char>(0x80U | ((codepoint >> 12U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
    } else {
        return false;
    }
    return true;
}

template <typename DigitCheck>
auto consume_digit_run(const std::string_view token, std::size_t& index, DigitCheck is_digit) -> bool {
    if (index >= token.size() or not is_digit(token[index])) {
        return false;
    }
    ++index;
    while (index < token.size()) {
        if (is_digit(token[index])) {
            ++index;
            continue;
        }
        if (token[index] == '_') {
            if (index + 1 >= token.size() or not is_digit(token[index + 1])) {
                return false;
            }
            index += 2;
            continue;
        }
        break;
    }
    return true;
}

auto is_decimal_digit(const char c) noexcept -> bool {
    return c >= '0' and c <= '9';
}

auto strip_underscores(const std::string_view token) -> std::string {
    std::string cleaned;
    cleaned.reserve(token.size());
    for (const char c : token) {
        if (c != '_') {
            cleaned.push_back(c);
        }
    }
    return cleaned;
}

auto is_special_float(const std::string_view token) noexcept -> bool {
    return token == "inf" or token == "+inf" or token == "-inf" or token == "nan" or token == "+nan"
           or token == "-nan";
}

auto parse_float_token(const std::string_view token, const std::size_t source_pos) -> double {
    if (token == "inf" or token == "+inf") {
        return std::numeric_limits<double>::infinity();
    }
    if (token == "-inf") {
        return -std::numeric_limits<double>::infinity();
    }
    if (token == "nan" or token == "+nan") {
        return std::numeric_limits<double>::quiet_NaN();
    }
    if (token == "-nan") {
        return -std::numeric_limits<double>::quiet_NaN();
    }

    std::size_t index = 0;
    if (index < token.size() and (token[index] == '+' or token[index] == '-')) {
        ++index;
    }
    if (not consume_digit_run(token, index, is_decimal_digit)) {
        fail_at(source_pos, "invalid float literal");
    }
    if (index < token.size() and token[index] == '.') {
        ++index;
        if (not consume_digit_run(token, index, is_decimal_digit)) {
            fail_at(source_pos, "invalid float literal");
        }
    }
    if (index < token.size() and (token[index] == 'e' or token[index] == 'E')) {
        ++index;
        if (index < token.size() and (token[index] == '+' or token[index] == '-')) {
            ++index;
        }
        if (not consume_digit_run(token, index, is_decimal_digit)) {
            fail_at(source_pos, "invalid float literal");
        }
    }
    if (index != token.size()) {
        fail_at(source_pos, "invalid float literal");
    }

    const std::string cleaned = strip_underscores(token);
    errno = 0;
    char* end = nullptr;
    const double value = std::strtod(cleaned.c_str(), &end);
    if (end != cleaned.c_str() + cleaned.size()) {
        fail_at(source_pos, "invalid float literal");
    }
    if (errno == ERANGE and not std::isfinite(value)) {
        fail_at(source_pos, "float literal is out of range");
    }
    return value;
}

auto parse_radix(const std::string_view token, const int base, const std::size_t source_pos) -> std::int64_t {
    std::uint64_t value = 0;
    const std::uint64_t limit = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    for (const char c : token) {
        if (c == '_') {
            continue;
        }
        const int digit = hex_value(c);
        if (digit < 0 or digit >= base) {
            fail_at(source_pos, "invalid integer literal");
        }
        const auto udigit = static_cast<std::uint64_t>(digit);
        if (value > (limit - udigit) / static_cast<std::uint64_t>(base)) {
            fail_at(source_pos, "integer literal is out of range");
        }
        value = value * static_cast<std::uint64_t>(base) + udigit;
    }
    return static_cast<std::int64_t>(value);
}

auto parse_integer_token(const std::string_view token, const std::size_t source_pos) -> std::int64_t {
    if (token.empty()) {
        fail_at(source_pos, "invalid integer literal");
    }
    std::size_t prefix_index = 0;
    if (token[0] == '+' or token[0] == '-') {
        prefix_index = 1;
    }
    if (prefix_index + 1 < token.size() and token[prefix_index] == '0') {
        const char kind = token[prefix_index + 1];
        if (kind == 'x' or kind == 'o' or kind == 'b') {
            if (prefix_index == 1) {
                fail_at(source_pos, "non-decimal integers cannot have a sign");
            }
            std::size_t index = 2;
            const int base = kind == 'x' ? 16 : kind == 'o' ? 8 : 2;
            const auto digit_check = [base](const char c) {
                const int digit = hex_value(c);
                return digit >= 0 and digit < base;
            };
            if (not consume_digit_run(token, index, digit_check) or index != token.size()) {
                fail_at(source_pos, "invalid integer literal");
            }
            return parse_radix(token.substr(2), base, source_pos);
        }
    }

    std::size_t index = 0;
    if (token[index] == '+' or token[index] == '-') {
        ++index;
    }
    if (not consume_digit_run(token, index, is_decimal_digit) or index != token.size()) {
        fail_at(source_pos, "invalid integer literal");
    }
    const std::string cleaned = strip_underscores(token);
    const std::size_t sign_length = cleaned[0] == '+' or cleaned[0] == '-' ? 1 : 0;
    if (cleaned.size() > sign_length + 1 and cleaned[sign_length] == '0') {
        fail_at(source_pos, "leading zeros are not allowed in decimal integers");
    }
    std::string parse_text = cleaned;
    if (!parse_text.empty() and parse_text[0] == '+') {
        parse_text.erase(parse_text.begin());
    }
    std::int64_t value = 0;
    const auto [end, error] = std::from_chars(
        parse_text.data(),
        parse_text.data() + parse_text.size(),
        value,
        10
    );
    if (error != std::errc{} or end != parse_text.data() + parse_text.size()) {
        fail_at(source_pos, "integer literal is out of range");
    }
    return value;
}

} // anonymous namespace

class TomlParser {
public:
    explicit TomlParser(const std::string_view text) : text_{text} {}

    auto run() -> TomlTable {
        TomlTable root;
        TomlTable* current = &root;
        while (true) {
            skip_ws_comments();
            if (eof()) {
                break;
            }
            if (peek() == '[') {
                ++pos_;
                const bool array_of_tables = peek() == '[';
                if (array_of_tables) {
                    ++pos_;
                }
                skip_horizontal();
                const std::vector<std::string> path = parse_key_path();
                skip_horizontal();
                expect_char(']');
                if (array_of_tables) {
                    expect_char(']');
                }
                current = array_of_tables ? open_array_table(root, path) : open_table(root, path);
                finish_line("table header");
                continue;
            }

            const std::vector<std::string> path = parse_key_path();
            skip_horizontal();
            expect_char('=');
            skip_horizontal();
            TomlValue value = parse_value();
            assign_dotted(*current, path, std::move(value));
            finish_line("key/value pair");
        }
        return root;
    }

private:
    auto eof() const noexcept -> bool {
        return pos_ >= text_.size();
    }

    auto peek(const std::size_t offset = 0) const noexcept -> char {
        return pos_ + offset < text_.size() ? text_[pos_ + offset] : '\0';
    }

    auto advance() -> char {
        if (eof()) {
            fail_at(pos_, "unexpected end of input");
        }
        return text_[pos_++];
    }

    auto skip_horizontal() -> void {
        while (not eof() and (peek() == ' ' or peek() == '\t')) {
            ++pos_;
        }
    }

    auto skip_comment() -> void {
        if (peek() == '#') {
            while (not eof() and peek() != '\n') {
                ++pos_;
            }
        }
    }

    auto skip_ws_comments() -> void {
        while (not eof()) {
            if (peek() == ' ' or peek() == '\t' or peek() == '\n') {
                ++pos_;
            } else if (peek() == '\r' and peek(1) == '\n') {
                pos_ += 2;
            } else if (peek() == '#') {
                skip_comment();
            } else {
                break;
            }
        }
    }

    auto finish_line(const std::string_view context) -> void {
        skip_horizontal();
        skip_comment();
        if (eof()) {
            return;
        }
        if (peek() == '\n') {
            ++pos_;
            return;
        }
        if (peek() == '\r' and peek(1) == '\n') {
            pos_ += 2;
            return;
        }
        fail_at(pos_, "unexpected content after " + std::string{context});
    }

    auto expect_char(const char expected) -> void {
        if (eof() or peek() != expected) {
            fail_at(pos_, std::string{"expected '"} + expected + "'");
        }
        ++pos_;
    }

    auto parse_key_segment() -> std::string {
        if (peek() == '"' or peek() == '\'') {
            return parse_quoted_string();
        }
        const std::size_t start = pos_;
        while (not eof() and is_bare_key_char(peek())) {
            ++pos_;
        }
        if (pos_ == start) {
            fail_at(pos_, "expected a key");
        }
        return std::string{text_.substr(start, pos_ - start)};
    }

    auto parse_key_path() -> std::vector<std::string> {
        std::vector<std::string> path;
        path.push_back(parse_key_segment());
        while (true) {
            skip_horizontal();
            if (peek() != '.') {
                break;
            }
            ++pos_;
            skip_horizontal();
            path.push_back(parse_key_segment());
        }
        return path;
    }

    auto parse_escape(std::string& out) -> void {
        if (eof()) {
            fail_at(pos_, "unterminated escape sequence");
        }
        const std::size_t escape_pos = pos_;
        const char escaped = advance();
        switch (escaped) {
            case 'b':
                out.push_back('\b');
                return;
            case 't':
                out.push_back('\t');
                return;
            case 'n':
                out.push_back('\n');
                return;
            case 'f':
                out.push_back('\f');
                return;
            case 'r':
                out.push_back('\r');
                return;
            case '"':
                out.push_back('"');
                return;
            case '\\':
                out.push_back('\\');
                return;
            case 'u':
            case 'U': {
                const std::size_t digits = escaped == 'u' ? 4 : 8;
                if (pos_ + digits > text_.size()) {
                    fail_at(escape_pos, "incomplete unicode escape");
                }
                std::uint32_t codepoint = 0;
                for (std::size_t i = 0; i < digits; ++i) {
                    const int digit = hex_value(text_[pos_ + i]);
                    if (digit < 0) {
                        fail_at(escape_pos, "invalid unicode escape");
                    }
                    codepoint = (codepoint << 4U) | static_cast<std::uint32_t>(digit);
                }
                pos_ += digits;
                if (not append_utf8(out, codepoint)) {
                    fail_at(escape_pos, "invalid unicode scalar value");
                }
                return;
            }
            default:
                fail_at(escape_pos, "invalid escape sequence");
        }
    }

    auto parse_quoted_string() -> std::string {
        const char quote = peek();
        const bool basic = quote == '"';
        const bool multiline = peek(1) == quote and peek(2) == quote;
        if (multiline) {
            pos_ += 3;
            if (peek() == '\n') {
                ++pos_;
            } else if (peek() == '\r' and peek(1) == '\n') {
                pos_ += 2;
            }
        } else {
            ++pos_;
        }

        std::string out;
        while (true) {
            if (eof()) {
                fail_at(pos_, "unterminated string");
            }
            if (multiline) {
                if (peek() == quote and peek(1) == quote and peek(2) == quote) {
                    pos_ += 3;
                    break;
                }
            } else if (peek() == quote) {
                ++pos_;
                break;
            }

            const std::size_t char_pos = pos_;
            char character = advance();
            if (character == '\r') {
                if (peek() != '\n') {
                    fail_at(char_pos, "bare carriage return in string");
                }
                ++pos_;
                character = '\n';
            }
            if (character == '\n') {
                if (not multiline) {
                    fail_at(char_pos, "newline in single-line string");
                }
                out.push_back('\n');
                continue;
            }
            if (basic and character == '\\') {
                if (multiline and (peek() == ' ' or peek() == '\t' or peek() == '\n' or peek() == '\r')) {
                    const std::size_t probe_start = pos_;
                    std::size_t probe = pos_;
                    bool saw_newline = false;
                    while (probe < text_.size()) {
                        if (text_[probe] == ' ' or text_[probe] == '\t') {
                            ++probe;
                        } else if (text_[probe] == '\n') {
                            saw_newline = true;
                            ++probe;
                        } else if (text_[probe] == '\r' and probe + 1 < text_.size() and text_[probe + 1] == '\n') {
                            saw_newline = true;
                            probe += 2;
                        } else {
                            break;
                        }
                    }
                    if (saw_newline) {
                        pos_ = probe;
                        continue;
                    }
                    pos_ = probe_start;
                }
                parse_escape(out);
                continue;
            }
            if (static_cast<unsigned char>(character) < 0x20U and character != '\t') {
                fail_at(char_pos, "control character in string");
            }
            out.push_back(character);
        }
        return out;
    }

    auto parse_value() -> TomlValue {
        if (eof()) {
            fail_at(pos_, "expected a value");
        }
        const char first = peek();
        if (first == '"' or first == '\'') {
            return TomlValue{parse_quoted_string()};
        }
        if (first == '[') {
            return parse_array();
        }
        if (first == '{') {
            return parse_inline_table();
        }

        const std::size_t token_start = pos_;
        while (not eof()) {
            const char c = peek();
            if (c == ' ' or c == '\t' or c == '\n' or c == '\r' or c == ',' or c == ']' or c == '}' or c == '#') {
                break;
            }
            ++pos_;
        }
        const std::string_view token = text_.substr(token_start, pos_ - token_start);
        if (token.empty()) {
            fail_at(token_start, "expected a value");
        }
        if (token == "true") {
            return TomlValue{true};
        }
        if (token == "false") {
            return TomlValue{false};
        }

        std::size_t prefix = 0;
        if (token[0] == '+' or token[0] == '-') {
            prefix = 1;
        }
        const bool radix_integer = prefix == 0 and token.size() > 2 and token[0] == '0'
                                   and (token[1] == 'x' or token[1] == 'o' or token[1] == 'b');
        if (radix_integer) {
            return TomlValue{parse_integer_token(token, token_start)};
        }
        const bool float_like = is_special_float(token) or token.find('.') != std::string_view::npos
                                or token.find('e') != std::string_view::npos
                                or token.find('E') != std::string_view::npos;
        if (float_like) {
            return TomlValue{parse_float_token(token, token_start)};
        }
        return TomlValue{parse_integer_token(token, token_start)};
    }

    auto parse_array() -> TomlValue {
        expect_char('[');
        TomlArray array;
        while (true) {
            skip_ws_comments();
            if (eof()) {
                fail_at(pos_, "unterminated array");
            }
            if (peek() == ']') {
                ++pos_;
                break;
            }
            array.push_back(parse_value());
            skip_ws_comments();
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            if (peek() == ']') {
                ++pos_;
                break;
            }
            fail_at(pos_, "expected ',' or ']' in array");
        }
        return TomlValue{std::move(array)};
    }

    auto parse_inline_table() -> TomlValue {
        expect_char('{');
        TomlTable table;
        skip_ws_comments();
        if (peek() == '}') {
            ++pos_;
            return TomlValue{std::move(table)};
        }
        while (true) {
            skip_ws_comments();
            const std::vector<std::string> path = parse_key_path();
            skip_ws_comments();
            expect_char('=');
            skip_ws_comments();
            TomlValue value = parse_value();
            assign_dotted(table, path, std::move(value));
            skip_ws_comments();
            if (peek() == ',') {
                ++pos_;
                skip_ws_comments();
                if (peek() == '}') {
                    ++pos_;
                    break;
                }
                continue;
            }
            if (peek() == '}') {
                ++pos_;
                break;
            }
            fail_at(pos_, "expected ',' or '}' in inline table");
        }
        return TomlValue{std::move(table)};
    }

    auto assign_dotted(TomlTable& table, const std::vector<std::string>& path, TomlValue value) -> void {
        TomlTable* node = &table;
        for (std::size_t i = 0; i + 1 < path.size(); ++i) {
            auto iterator = node->find(path[i]);
            if (iterator == node->end()) {
                auto [inserted, ok] = node->emplace(path[i], TomlValue{TomlTable{}});
                (void)ok;
                node = std::get_if<TomlTable>(&inserted->second.data);
                continue;
            }
            if (auto* nested = std::get_if<TomlTable>(&iterator->second.data)) {
                node = nested;
                continue;
            }
            if (auto* array = std::get_if<TomlArray>(&iterator->second.data);
                array != nullptr and aot_arrays_.contains(&iterator->second) and not array->empty()) {
                if (auto* nested = std::get_if<TomlTable>(&array->back().data)) {
                    node = nested;
                    continue;
                }
            }
            fail_at(pos_, "key path conflicts with an existing value");
        }
        if (node->contains(path.back())) {
            fail_at(pos_, "duplicate key '" + path.back() + "'");
        }
        node->emplace(path.back(), std::move(value));
    }

    auto resolve_parent(TomlTable& root, const std::vector<std::string>& path) -> TomlTable& {
        TomlTable* node = &root;
        for (std::size_t i = 0; i + 1 < path.size(); ++i) {
            auto iterator = node->find(path[i]);
            if (iterator == node->end()) {
                auto [inserted, ok] = node->emplace(path[i], TomlValue{TomlTable{}});
                (void)ok;
                node = std::get_if<TomlTable>(&inserted->second.data);
                continue;
            }
            if (auto* nested = std::get_if<TomlTable>(&iterator->second.data)) {
                node = nested;
                continue;
            }
            if (auto* array = std::get_if<TomlArray>(&iterator->second.data);
                array != nullptr and aot_arrays_.contains(&iterator->second) and not array->empty()) {
                if (auto* nested = std::get_if<TomlTable>(&array->back().data)) {
                    node = nested;
                    continue;
                }
            }
            fail_at(pos_, "table path conflicts with an existing value");
        }
        return *node;
    }

    auto open_table(TomlTable& root, const std::vector<std::string>& path) -> TomlTable* {
        TomlTable& parent = resolve_parent(root, path);
        std::string joined;
        for (const std::string& segment : path) {
            if (!joined.empty()) {
                joined.push_back('.');
            }
            joined += segment;
        }
        auto iterator = parent.find(path.back());
        if (iterator == parent.end()) {
            auto [inserted, ok] = parent.emplace(path.back(), TomlValue{TomlTable{}});
            (void)ok;
            defined_tables_.insert(joined);
            return std::get_if<TomlTable>(&inserted->second.data);
        }
        auto* table = std::get_if<TomlTable>(&iterator->second.data);
        if (table == nullptr) {
            fail_at(pos_, "table conflicts with an existing value");
        }
        if (defined_tables_.contains(joined)) {
            fail_at(pos_, "duplicate table '" + joined + "'");
        }
        defined_tables_.insert(joined);
        return table;
    }

    auto open_array_table(TomlTable& root, const std::vector<std::string>& path) -> TomlTable* {
        TomlTable& parent = resolve_parent(root, path);
        auto iterator = parent.find(path.back());
        if (iterator == parent.end()) {
            auto [inserted, ok] = parent.emplace(path.back(), TomlValue{TomlArray{}});
            (void)ok;
            iterator = inserted;
            aot_arrays_.insert(&iterator->second);
        } else if (not aot_arrays_.contains(&iterator->second)) {
            fail_at(pos_, "array-of-tables conflicts with an existing value");
        }
        auto* array = std::get_if<TomlArray>(&iterator->second.data);
        if (array == nullptr) {
            fail_at(pos_, "array-of-tables conflicts with an existing value");
        }
        array->push_back(TomlValue{TomlTable{}});
        return std::get_if<TomlTable>(&array->back().data);
    }

    std::string_view text_;
    std::size_t pos_{};
    std::set<std::string> defined_tables_;
    std::set<const TomlValue*> aot_arrays_;
};

auto parse_toml(const std::string_view text) -> std::expected<TomlTable, TomlParseError> {
    try {
        TomlParser parser{text};
        return parser.run();
    } catch (const ParseFailure& failure) {
        const auto [line, column] = line_and_column(text, failure.pos);
        return std::unexpected(TomlParseError{.line = line, .column = column, .detail = failure.message});
    }
}

} // namespace clubmoss::cli
