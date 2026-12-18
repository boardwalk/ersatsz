// See text.h.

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

// How long a line may be before a list or a map is spread over several.
constexpr std::size_t kLineLength = 100;
constexpr std::string_view kHex = "0123456789abcdef";

void put_text(std::string& out, std::string_view text) {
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

// A real number as the shortest decimal that reads back as it, made to
// look like a real number and not a whole one.
template <typename Real> void put_real(std::string& out, Real real) {
    if (std::isnan(real)) {
        out += "NaN";
        return;
    }
    if (std::isinf(real)) {
        out += real < 0 ? "-Infinity" : "Infinity";
        return;
    }
    std::array<char, 40> digits{};
    const std::to_chars_result result =
        std::to_chars(digits.data(), digits.data() + digits.size(), real);
    const std::string_view written(digits.data(),
                                   static_cast<std::size_t>(result.ptr - digits.data()));
    out += written;
    if (written.find_first_of(".e") == std::string_view::npos) {
        out += ".0";
    }
}

struct Putting {
    std::string& out;
    // How far in a line begins, and whether lists and maps may be spread
    // over several.
    std::size_t indent;
    bool spread;

    void operator()(Nothing /*nothing*/) const {
        out += "null";
    }
    void operator()(bool truth) const {
        out += truth ? "true" : "false";
    }
    void operator()(std::uint64_t whole) const {
        out += std::to_string(whole);
    }
    void operator()(std::int64_t whole) const {
        out += std::to_string(whole);
    }
    void operator()(float real) const {
        put_real(out, real);
    }
    void operator()(double real) const {
        put_real(out, real);
        out += "_3";
    }
    void operator()(const std::string& text) const {
        put_text(out, text);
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
        group('[', ']', list.items.size(), [&](std::size_t at, const Putting& inner) {
            std::visit(inner, list.items[at].held());
        });
    }
    void operator()(const Map& map) const {
        group('{', '}', map.fields().size(), [&](std::size_t at, const Putting& inner) {
            put_text(out, map.fields()[at].first);
            out += ": ";
            std::visit(inner, map.fields()[at].second.held());
        });
    }

    // A list or a map: on one line if that is short enough, or else each
    // part on a line of its own.
    template <typename Part>
    void group(char open, char close, std::size_t count, const Part& part) const {
        const std::size_t from = out.size();
        out.push_back(open);
        for (std::size_t at = 0; at < count; ++at) {
            out += at == 0 ? "" : ", ";
            part(at, Putting{.out = out, .indent = indent, .spread = false});
        }
        out.push_back(close);
        if (!spread || count == 0 || indent + (out.size() - from) <= kLineLength) {
            return;
        }
        out.resize(from);
        out.push_back(open);
        for (std::size_t at = 0; at < count; ++at) {
            out += at == 0 ? "\n" : ",\n";
            out.append(indent + 2, ' ');
            part(at, Putting{.out = out, .indent = indent + 2, .spread = true});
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

std::optional<unsigned> hex_digit(char c) {
    const std::size_t at = kHex.find(static_cast<char>(c >= 'A' && c <= 'F' ? c - 'A' + 'a' : c));
    return at == std::string_view::npos ? std::nullopt : std::optional(static_cast<unsigned>(at));
}

// What is between the quotation marks of some text, the first of which has
// been taken.
std::optional<std::string> take_text(std::string_view& text) {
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
            // Only the characters that are written so here: those below a
            // space. Any other is written as itself.
            const std::optional<unsigned> high = hex_digit(text[0]);
            const std::optional<unsigned> low = hex_digit(text[1]);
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
        const std::optional<unsigned> high = hex_digit(text[0]);
        const std::optional<unsigned> low = hex_digit(text[1]);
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

// A real number's width, if it is said after it: eight bytes for _3, and
// four for the two narrower.
bool takes_eight_bytes(std::string_view& text) {
    if (take(text, "_3")) {
        return true;
    }
    static_cast<void>(take(text, "_2") || take(text, "_1"));
    return false;
}

Value real_of(double real, bool eight_bytes) {
    return eight_bytes ? Value(real) : Value(static_cast<float>(real));
}

// A number of one kind read from all of some digits, if they are one.
template <typename Number> std::optional<Value> number_of(std::string_view digits) {
    Number read = 0;
    const char* last = digits.data() + digits.size();
    // It is told where the digits end, and does not look for an end itself.
    // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage)
    const std::from_chars_result result = std::from_chars(digits.data(), last, read);
    if (result.ec != std::errc() || result.ptr != last) {
        return std::nullopt;
    }
    return Value(read);
}

// How much of the front of some text is the digits of a number, and
// whether it is a real one.
std::size_t digits_of(std::string_view text, bool& real) {
    std::size_t length = 0;
    while (length < text.size()) {
        const char c = text[length];
        const bool sign = (c == '-' || c == '+') &&
                          (length == 0 || text[length - 1] == 'e' || text[length - 1] == 'E');
        if (c == '.' || c == 'e' || c == 'E') {
            real = true;
        } else if ((c < '0' || c > '9') && !sign) {
            break;
        }
        length += 1;
    }
    return length;
}

std::optional<Value> take_number(std::string_view& text) {
    const bool below = text.starts_with('-');
    std::string_view named = text.substr(below ? 1 : 0);
    const bool infinite = take(named, "Infinity");
    if (infinite || take(named, "NaN")) {
        text = named;
        const double real = infinite ? std::numeric_limits<double>::infinity()
                                     : std::numeric_limits<double>::quiet_NaN();
        return real_of(below ? -real : real, takes_eight_bytes(text));
    }
    bool real = false;
    const std::string_view digits = text.substr(0, digits_of(text, real));
    text.remove_prefix(digits.size());
    if (real) {
        // Read at the width it is to have: read wider and then narrowed, it
        // could be rounded twice.
        return takes_eight_bytes(text) ? number_of<double>(digits) : number_of<float>(digits);
    }
    return below ? number_of<std::int64_t>(digits) : number_of<std::uint64_t>(digits);
}

// Lists and maps are read as they are written: within each other, no
// deeper than kDeepest.
// NOLINTBEGIN(misc-no-recursion)
std::optional<Value> take_any(std::string_view& text, int depth);

// The parts of a list or a map, whose opening has been taken, up to its
// `close`: each read by `part`, with a comma between.
template <typename Part> bool take_parts(std::string_view& text, char close, const Part& part) {
    skip_space(text);
    while (!text.empty() && text.front() != close) {
        if (!part()) {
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

// A list, whose opening has been taken.
std::optional<Value> take_list(std::string_view& text, int depth) {
    List list;
    const bool good = take_parts(text, ']', [&] {
        std::optional<Value> item = take_any(text, depth + 1);
        if (item) {
            list.items.push_back(std::move(*item));
        }
        return item.has_value();
    });
    return good ? std::optional(Value(std::move(list))) : std::nullopt;
}

// A map, whose opening has been taken.
std::optional<Value> take_map(std::string_view& text, int depth) {
    Map map;
    const bool good = take_parts(text, '}', [&] {
        std::optional<std::string> name = take(text, "\"") ? take_text(text) : std::nullopt;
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
    return good ? std::optional(Value(std::move(map))) : std::nullopt;
}

std::optional<Value> take_any(std::string_view& text, int depth) {
    constexpr int kDeepest = 64;
    skip_space(text);
    if (text.empty() || depth > kDeepest) {
        return std::nullopt;
    }
    if (take(text, "null")) {
        return Value(Nothing{});
    }
    if (take(text, "true")) {
        return Value(true);
    }
    if (take(text, "false")) {
        return Value(false);
    }
    if (take(text, "\"")) {
        std::optional<std::string> read = take_text(text);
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

std::string text_of(const Value& value, std::size_t indent) {
    std::string out;
    std::visit(Putting{.out = out, .indent = indent, .spread = true}, value.held());
    return out;
}

std::optional<Value> take_value(std::string_view& text) {
    return take_any(text, 0);
}

std::optional<Value> value_of_text(std::string_view text) {
    std::optional<Value> value = take_value(text);
    skip_space(text);
    if (!text.empty()) {
        return std::nullopt;
    }
    return value;
}

} // namespace record
