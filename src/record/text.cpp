
#include "record/text.h"

#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <system_error>
#include <utility>

namespace record {

namespace {

// Longer lists and maps are split over several lines.
constexpr std::size_t kLineLength = 100;
constexpr std::string_view kHex = "0123456789abcdef";

void append_text(std::string& out, std::string_view text) {
    out.push_back('"');
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\') {
            out.push_back('\\');
            out.push_back(c);
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (c == '\t') {
            out += "\\t";
        } else if (byte < 0x20U || byte == 0x7fU) {
            out += "\\u00";
            out.push_back(kHex[byte >> 4U]);
            out.push_back(kHex[byte & 0xfU]);
        } else {
            out.push_back(c);
        }
    }
    out.push_back('"');
}

// Uses the shortest digits that read back exactly, and always looks like a
// float.
template <typename Real> void append_number(std::string& out, Real number) {
    if (std::isnan(number)) {
        out += "NaN";
        return;
    }
    if (std::isinf(number)) {
        out += number < 0 ? "-Infinity" : "Infinity";
        return;
    }
    std::array<char, 40> digits{};
    const std::to_chars_result result =
        std::to_chars(digits.data(), digits.data() + digits.size(), number);
    const std::string_view shortest(digits.data(),
                                    static_cast<std::size_t>(result.ptr - digits.data()));
    out += shortest;
    if (shortest.find_first_of(".e") == std::string_view::npos) {
        out += ".0";
    }
}

struct TextWriter {
    std::string& out;
    std::size_t indent;
    bool multiline;

    void operator()(Null /*null*/) const {
        out += "null";
    }
    void operator()(bool boolean) const {
        out += boolean ? "true" : "false";
    }
    void operator()(std::uint64_t integer) const {
        out += std::to_string(integer);
    }
    void operator()(std::int64_t integer) const {
        out += std::to_string(integer);
    }
    void operator()(float number) const {
        append_number(out, number);
    }
    void operator()(double number) const {
        append_number(out, number);
        out += "_3";
    }
    void operator()(const std::string& text) const {
        append_text(out, text);
    }
    void operator()(const Bytes& bytes) const {
        out += "h'";
        for (const char c : bytes.bytes) {
            const auto byte = static_cast<unsigned char>(c);
            out.push_back(kHex[byte >> 4U]);
            out.push_back(kHex[byte & 0xfU]);
        }
        out.push_back('\'');
    }
    void operator()(const List& list) const {
        append_group('[', ']', list.items.size(), [&](std::size_t index, const TextWriter& writer) {
            std::visit(writer, list.items[index].get_content());
        });
    }
    void operator()(const Map& map) const {
        append_group('{', '}', map.get_fields().size(),
                     [&](std::size_t index, const TextWriter& writer) {
                         append_text(out, map.get_fields()[index].first);
                         out += ": ";
                         std::visit(writer, map.get_fields()[index].second.get_content());
                     });
    }

    // Tries one line first.
    template <typename Part>
    void append_group(char open, char close, std::size_t count, const Part& write_item) const {
        const std::size_t start = out.size();
        out.push_back(open);
        for (std::size_t index = 0; index < count; ++index) {
            out += index == 0 ? "" : ", ";
            write_item(index, TextWriter{.out = out, .indent = indent, .multiline = false});
        }
        out.push_back(close);
        if (!multiline || count == 0 || indent + (out.size() - start) <= kLineLength) {
            return;
        }
        out.resize(start);
        out.push_back(open);
        for (std::size_t index = 0; index < count; ++index) {
            out += index == 0 ? "\n" : ",\n";
            out.append(indent + 2, ' ');
            write_item(index, TextWriter{.out = out, .indent = indent + 2, .multiline = true});
        }
        out.push_back('\n');
        out.append(indent, ' ');
        out.push_back(close);
    }
};

bool is_space(char c) {
    return c == ' ' || c == '\n' || c == '\r' || c == '\t';
}

void skip_space(std::string_view& text) {
    while (!text.empty() && is_space(text.front())) {
        text.remove_prefix(1);
    }
}

bool take(std::string_view& text, std::string_view word) {
    if (!text.starts_with(word)) {
        return false;
    }
    text.remove_prefix(word.size());
    return true;
}

std::optional<unsigned> parse_hex_digit(char c) {
    const std::size_t digit =
        kHex.find(static_cast<char>(c >= 'A' && c <= 'F' ? c - 'A' + 'a' : c));
    return digit == std::string_view::npos ? std::nullopt
                                           : std::optional(static_cast<unsigned>(digit));
}

// Starts after the opening quote.
std::optional<std::string> take_quoted_text(std::string_view& text) {
    std::string out;
    while (!text.empty() && text.front() != '"') {
        char c = text.front();
        text.remove_prefix(1);
        if (c != '\\') {
            out.push_back(c);
            continue;
        }
        if (text.empty()) {
            return std::nullopt;
        }
        c = text.front();
        text.remove_prefix(1);
        if (c == 'n') {
            out.push_back('\n');
        } else if (c == 'r') {
            out.push_back('\r');
        } else if (c == 't') {
            out.push_back('\t');
        } else if (c == '"' || c == '\\' || c == '/') {
            out.push_back(c);
        } else if (c == 'u' && text.size() >= 4 && take(text, "00")) {
            // Only control characters are written this way.
            const std::optional<unsigned> high = parse_hex_digit(text[0]);
            const std::optional<unsigned> low = parse_hex_digit(text[1]);
            if (!high || !low || *high >= 8) {
                return std::nullopt;
            }
            out.push_back(static_cast<char>((*high << 4U) | *low));
            text.remove_prefix(2);
        } else {
            return std::nullopt;
        }
    }
    if (!take(text, "\"")) {
        return std::nullopt;
    }
    return out;
}

std::optional<Value> take_bytes(std::string_view& text) {
    Bytes bytes;
    while (text.size() >= 2 && text.front() != '\'') {
        const std::optional<unsigned> high = parse_hex_digit(text[0]);
        const std::optional<unsigned> low = parse_hex_digit(text[1]);
        if (!high || !low) {
            return std::nullopt;
        }
        bytes.bytes.push_back(static_cast<char>((*high << 4U) | *low));
        text.remove_prefix(2);
    }
    if (!take(text, "'")) {
        return std::nullopt;
    }
    return Value(std::move(bytes));
}

// The suffixes _1 and _2 are for narrower floats, which are read as four
// bytes.
bool take_double_suffix(std::string_view& text) {
    if (take(text, "_3")) {
        return true;
    }
    static_cast<void>(take(text, "_2") || take(text, "_1"));
    return false;
}

Value make_number_value(double number, bool is_double) {
    return is_double ? Value(number) : Value(static_cast<float>(number));
}

template <typename Number> std::optional<Value> parse_number(std::string_view digits) {
    Number number = 0;
    const char* end = digits.data() + digits.size();
    // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage)
    const std::from_chars_result result = std::from_chars(digits.data(), end, number);
    if (result.ec != std::errc() || result.ptr != end) {
        return std::nullopt;
    }
    return Value(number);
}

// `is_float` is set to true if the number has a point or an exponent.
std::size_t count_digits(std::string_view text, bool& is_float) {
    std::size_t length = 0;
    while (length < text.size()) {
        const char c = text[length];
        const bool is_sign = (c == '-' || c == '+') &&
                             (length == 0 || text[length - 1] == 'e' || text[length - 1] == 'E');
        if (c == '.' || c == 'e' || c == 'E') {
            is_float = true;
        } else if ((c < '0' || c > '9') && !is_sign) {
            break;
        }
        length += 1;
    }
    return length;
}

std::optional<Value> take_number(std::string_view& text) {
    const bool negative = text.starts_with('-');
    std::string_view word = text.substr(negative ? 1 : 0);
    const bool infinite = take(word, "Infinity");
    if (infinite || take(word, "NaN")) {
        text = word;
        const double is_float = infinite ? std::numeric_limits<double>::infinity()
                                         : std::numeric_limits<double>::quiet_NaN();
        return make_number_value(negative ? -is_float : is_float, take_double_suffix(text));
    }
    bool is_float = false;
    const std::string_view digits = text.substr(0, count_digits(text, is_float));
    text.remove_prefix(digits.size());
    if (is_float) {
        // Reading a wider float and converting it could round twice.
        return take_double_suffix(text) ? parse_number<double>(digits)
                                        : parse_number<float>(digits);
    }
    return negative ? parse_number<std::int64_t>(digits) : parse_number<std::uint64_t>(digits);
}

// NOLINTBEGIN(misc-no-recursion)
std::optional<Value> take_any(std::string_view& text, int depth);

// These start after the opening bracket.
template <typename Part>
bool take_items(std::string_view& text, char close, const Part& take_item) {
    skip_space(text);
    while (!text.empty() && text.front() != close) {
        if (!take_item()) {
            return false;
        }
        skip_space(text);
        if (!take(text, ",")) {
            break;
        }
        skip_space(text);
    }
    return take(text, std::string_view(&close, 1));
}

std::optional<Value> take_list(std::string_view& text, int depth) {
    List list;
    const bool valid = take_items(text, ']', [&] {
        std::optional<Value> item = take_any(text, depth + 1);
        if (item) {
            list.items.push_back(std::move(*item));
        }
        return item.has_value();
    });
    return valid ? std::optional(Value(std::move(list))) : std::nullopt;
}

std::optional<Value> take_map(std::string_view& text, int depth) {
    Map map;
    const bool valid = take_items(text, '}', [&] {
        std::optional<std::string> name = take(text, "\"") ? take_quoted_text(text) : std::nullopt;
        skip_space(text);
        if (!name || map.find(*name) != nullptr || !take(text, ":")) {
            return false;
        }
        std::optional<Value> value = take_any(text, depth + 1);
        if (value) {
            map.set(std::move(*name), std::move(*value));
        }
        return value.has_value();
    });
    return valid ? std::optional(Value(std::move(map))) : std::nullopt;
}

std::optional<Value> take_any(std::string_view& text, int depth) {
    constexpr int kMaxDepth = 64;
    skip_space(text);
    if (text.empty() || depth > kMaxDepth) {
        return std::nullopt;
    }
    if (take(text, "null")) {
        return Value(Null{});
    }
    if (take(text, "true")) {
        return Value(true);
    }
    if (take(text, "false")) {
        return Value(false);
    }
    if (take(text, "\"")) {
        std::optional<std::string> read = take_quoted_text(text);
        return read ? std::optional(Value(std::move(*read))) : std::nullopt;
    }
    if (take(text, "h'")) {
        return take_bytes(text);
    }
    if (take(text, "[")) {
        return take_list(text, depth);
    }
    if (take(text, "{")) {
        return take_map(text, depth);
    }
    return take_number(text);
}
// NOLINTEND(misc-no-recursion)

} // namespace

std::string write_text(const Value& value, std::size_t indent) {
    std::string out;
    std::visit(TextWriter{.out = out, .indent = indent, .multiline = true}, value.get_content());
    return out;
}

std::optional<Value> take_value(std::string_view& text) {
    return take_any(text, 0);
}

std::optional<Value> read_text(std::string_view text) {
    std::optional<Value> value = take_value(text);
    skip_space(text);
    if (!text.empty()) {
        return std::nullopt;
    }
    return value;
}

} // namespace record
