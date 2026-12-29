
#include "record/cbor.h"

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace record {

namespace {

// The top three bits of an item's first byte.
enum MajorType : std::uint8_t {
    kUnsigned = 0,
    kNegative = 1,
    kBytes = 2,
    kText = 3,
    kList = 4,
    kMap = 5,
    kTag = 6,
    kSimple = 7,
};

// The low five bits of the first byte: the number itself, the size of the
// number that follows, or a simple value.
constexpr unsigned kOneByte = 24;
constexpr unsigned kTwoBytes = 25;
constexpr unsigned kFourBytes = 26;
constexpr unsigned kEightBytes = 27;
constexpr unsigned kFalse = 20;
constexpr unsigned kTrue = 21;
constexpr unsigned kNull = 22;

constexpr char make_simple_byte(unsigned low) {
    return static_cast<char>((unsigned{kSimple} << 5U) | low);
}

constexpr int kMaxDepth = 64;

void append_bytes(std::string& out, std::uint64_t value, unsigned count) {
    for (unsigned byte = count; byte > 0; --byte) {
        out.push_back(static_cast<char>((value >> (8U * (byte - 1U))) & 0xffU));
    }
}

void append_header(std::string& out, MajorType major, std::uint64_t number) {
    const auto append_first_byte = [&](unsigned low) {
        out.push_back(static_cast<char>((unsigned{major} << 5U) | low));
    };
    if (number < kOneByte) {
        append_first_byte(static_cast<unsigned>(number));
    } else if (number <= 0xffU) {
        append_first_byte(kOneByte);
        append_bytes(out, number, 1);
    } else if (number <= 0xffffU) {
        append_first_byte(kTwoBytes);
        append_bytes(out, number, 2);
    } else if (number <= 0xffffffffU) {
        append_first_byte(kFourBytes);
        append_bytes(out, number, 4);
    } else {
        append_first_byte(kEightBytes);
        append_bytes(out, number, 8);
    }
}

void append_value(std::string& out, const Value& value);

struct CborWriter {
    std::string& out;

    void operator()(Null /*null*/) const {
        out.push_back(make_simple_byte(kNull));
    }
    void operator()(bool boolean) const {
        out.push_back(make_simple_byte(boolean ? kTrue : kFalse));
    }
    void operator()(std::uint64_t integer) const {
        append_header(out, kUnsigned, integer);
    }
    void operator()(std::int64_t integer) const {
        // CBOR stores -1 - n.
        append_header(out, kNegative, ~static_cast<std::uint64_t>(integer));
    }
    void operator()(float number) const {
        out.push_back(make_simple_byte(kFourBytes));
        append_bytes(out, std::bit_cast<std::uint32_t>(number), 4);
    }
    void operator()(double number) const {
        out.push_back(make_simple_byte(kEightBytes));
        append_bytes(out, std::bit_cast<std::uint64_t>(number), 8);
    }
    void operator()(const std::string& text) const {
        append_header(out, kText, text.size());
        out.append(text);
    }
    void operator()(const Bytes& bytes) const {
        append_header(out, kBytes, bytes.bytes.size());
        out.append(bytes.bytes);
    }
    void operator()(const List& list) const {
        append_header(out, kList, list.items.size());
        for (const Value& item : list.items) {
            append_value(out, item);
        }
    }
    void operator()(const Map& map) const {
        append_header(out, kMap, map.get_fields().size());
        for (const auto& [name, value] : map.get_fields()) {
            append_header(out, kText, name.size());
            out.append(name);
            append_value(out, value);
        }
    }
};

void append_value(std::string& out, const Value& value) {
    std::visit(CborWriter{out}, value.get_content());
}

// Converts a float of two bytes, without loss.
float convert_half(std::uint64_t bits) {
    const auto exponent = static_cast<int>((bits >> 10U) & 0x1fU);
    const auto fraction = static_cast<float>(bits & 0x3ffU);
    float value = 0.0F;
    if (exponent == 0) {
        value = std::ldexp(fraction, -24);
    } else if (exponent != 31) {
        value = std::ldexp(fraction + 1024.0F, exponent - 25);
    } else {
        value = fraction == 0.0F ? HUGE_VALF : std::nanf("");
    }
    return (bits & 0x8000U) != 0 ? -value : value;
}

// NOLINTBEGIN(misc-no-recursion)
class CborReader {
public:
    explicit CborReader(std::string_view bytes) : rest_(bytes) {}

    [[nodiscard]] bool is_done() const {
        return rest_.empty();
    }

    std::optional<Value> read_item(int depth) {
        unsigned low = 0;
        const std::optional<MajorType> major = read_first_byte(low);
        if (!major || depth > kMaxDepth) {
            return std::nullopt;
        }
        if (*major == kSimple) {
            return read_simple(low);
        }
        const std::optional<std::uint64_t> number = this->read_number(low);
        if (!number) {
            return std::nullopt;
        }
        switch (*major) {
        case kUnsigned:
            return Value(*number);
        case kNegative:
            if (*number > 0x7fffffffffffffffU) {
                return std::nullopt;
            }
            return Value(static_cast<std::int64_t>(~*number));
        case kBytes:
        case kText: {
            const std::optional<std::string_view> bytes = take_bytes(*number);
            if (!bytes) {
                return std::nullopt;
            }
            return *major == kText ? Value(std::string(*bytes)) : Value(Bytes{std::string(*bytes)});
        }
        case kList:
            return read_list(*number, depth);
        case kMap:
            return read_map(*number, depth);
        default:
            return std::nullopt;
        }
    }

private:
    std::optional<MajorType> read_first_byte(unsigned& low) {
        if (rest_.empty()) {
            return std::nullopt;
        }
        const auto byte = static_cast<unsigned char>(rest_.front());
        rest_.remove_prefix(1);
        low = byte & 0x1fU;
        return static_cast<MajorType>(byte >> 5U);
    }

    std::optional<std::string_view> take_bytes(std::uint64_t count) {
        if (count > rest_.size()) {
            return std::nullopt;
        }
        const std::string_view bytes = rest_.substr(0, static_cast<std::size_t>(count));
        rest_.remove_prefix(static_cast<std::size_t>(count));
        return bytes;
    }

    std::optional<std::uint64_t> read_big_endian(unsigned count) {
        const std::optional<std::string_view> bytes = take_bytes(count);
        if (!bytes) {
            return std::nullopt;
        }
        std::uint64_t value = 0;
        for (const char byte : *bytes) {
            value = (value << 8U) | static_cast<unsigned char>(byte);
        }
        return value;
    }

    std::optional<std::uint64_t> read_number(unsigned low) {
        if (low < kOneByte) {
            return low;
        }
        if (low > kEightBytes) {
            return std::nullopt;
        }
        return read_big_endian(1U << (low - kOneByte));
    }

    std::optional<Value> read_simple(unsigned low) {
        if (low == kFalse || low == kTrue) {
            return Value(low == kTrue);
        }
        if (low == kNull) {
            return Value(Null{});
        }
        if (low < kTwoBytes || low > kEightBytes) {
            return std::nullopt;
        }
        const std::optional<std::uint64_t> bits = read_big_endian(1U << (low - kOneByte));
        if (!bits) {
            return std::nullopt;
        }
        if (low == kTwoBytes) {
            return Value(convert_half(*bits));
        }
        if (low == kFourBytes) {
            return Value(std::bit_cast<float>(static_cast<std::uint32_t>(*bits)));
        }
        return Value(std::bit_cast<double>(*bits));
    }

    std::optional<Value> read_list(std::uint64_t count, int depth) {
        List list;
        for (std::uint64_t index = 0; index < count; ++index) {
            std::optional<Value> item = read_item(depth + 1);
            if (!item) {
                return std::nullopt;
            }
            list.items.push_back(std::move(*item));
        }
        return Value(std::move(list));
    }

    std::optional<Value> read_map(std::uint64_t count, int depth) {
        Map map;
        for (std::uint64_t index = 0; index < count; ++index) {
            unsigned low = 0;
            const std::optional<MajorType> major = read_first_byte(low);
            const std::optional<std::uint64_t> length =
                major == kText ? read_number(low) : std::nullopt;
            const std::optional<std::string_view> name =
                length ? take_bytes(*length) : std::nullopt;
            if (!name) {
                return std::nullopt;
            }
            // Sorting the names here would let a stranger's message take minutes.
            std::optional<Value> value = read_item(depth + 1);
            if (!value || !map.append(std::string(*name), std::move(*value))) {
                return std::nullopt;
            }
        }
        return Value(std::move(map));
    }

    std::string_view rest_;
};
// NOLINTEND(misc-no-recursion)

} // namespace

std::string write_cbor(const Value& value) {
    std::string out;
    append_value(out, value);
    return out;
}

std::optional<Value> read_cbor(std::string_view bytes) {
    CborReader taking(bytes);
    std::optional<Value> value = taking.read_item(0);
    if (!value || !taking.is_done()) {
        return std::nullopt;
    }
    return value;
}

} // namespace record
