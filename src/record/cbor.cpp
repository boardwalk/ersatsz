// See cbor.h.

#include "record/cbor.h"

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace record {

namespace {

// The kinds CBOR has, in the top three bits of an item's first byte.
enum Major : std::uint8_t {
    kWhole = 0,
    kBelowNought = 1,
    kBytes = 2,
    kText = 3,
    kList = 4,
    kMap = 5,
    kTag = 6,
    kOther = 7,
};

// What the low five bits of the first byte say when they do not hold the
// number themselves: how many bytes after it do. And, of kOther, which
// simple value or width of real number it is.
constexpr unsigned kOneByte = 24;
constexpr unsigned kTwoBytes = 25;
constexpr unsigned kFourBytes = 26;
constexpr unsigned kEightBytes = 27;
constexpr unsigned kFalse = 20;
constexpr unsigned kTrue = 21;
constexpr unsigned kNull = 22;

// The first byte of one of CBOR's other kinds: a simple value, or the width
// of a real number.
constexpr char other_first(unsigned low) {
    return static_cast<char>((unsigned{kOther} << 5U) | low);
}

// How deep lists and maps may be within each other when they are read.
constexpr int kDeepest = 64;

void put_bytes(std::string& out, std::uint64_t value, unsigned count) {
    for (unsigned byte = count; byte > 0; --byte) {
        out.push_back(static_cast<char>((value >> (8U * (byte - 1U))) & 0xffU));
    }
}

// An item's first byte and the number that goes with it, in as few bytes
// as hold it.
void put_head(std::string& out, Major major, std::uint64_t number) {
    const auto first = [&](unsigned low) {
        out.push_back(static_cast<char>((unsigned{major} << 5U) | low));
    };
    if (number < kOneByte) {
        first(static_cast<unsigned>(number));
    } else if (number <= 0xffU) {
        first(kOneByte);
        put_bytes(out, number, 1);
    } else if (number <= 0xffffU) {
        first(kTwoBytes);
        put_bytes(out, number, 2);
    } else if (number <= 0xffffffffU) {
        first(kFourBytes);
        put_bytes(out, number, 4);
    } else {
        first(kEightBytes);
        put_bytes(out, number, 8);
    }
}

void put(std::string& out, const Value& value);

struct Putting {
    std::string& out;

    void operator()(Nothing /*nothing*/) const {
        out.push_back(other_first(kNull));
    }
    void operator()(bool truth) const {
        out.push_back(other_first(truth ? kTrue : kFalse));
    }
    void operator()(std::uint64_t whole) const {
        put_head(out, kWhole, whole);
    }
    // A number below nought is written as how far below minus one it is.
    void operator()(std::int64_t whole) const {
        put_head(out, kBelowNought, ~static_cast<std::uint64_t>(whole));
    }
    void operator()(float real) const {
        out.push_back(other_first(kFourBytes));
        put_bytes(out, std::bit_cast<std::uint32_t>(real), 4);
    }
    void operator()(double real) const {
        out.push_back(other_first(kEightBytes));
        put_bytes(out, std::bit_cast<std::uint64_t>(real), 8);
    }
    void operator()(const std::string& text) const {
        put_head(out, kText, text.size());
        out.append(text);
    }
    void operator()(const Bytes& bytes) const {
        put_head(out, kBytes, bytes.bytes.size());
        out.append(bytes.bytes);
    }
    void operator()(const List& list) const {
        put_head(out, kList, list.items.size());
        for (const Value& item : list.items) {
            put(out, item);
        }
    }
    void operator()(const Map& map) const {
        put_head(out, kMap, map.fields().size());
        for (const auto& [name, value] : map.fields()) {
            put_head(out, kText, name.size());
            out.append(name);
            put(out, value);
        }
    }
};

void put(std::string& out, const Value& value) {
    std::visit(Putting{out}, value.held());
}

// A real number of two bytes, as one of four: exactly.
float from_half(std::uint64_t bits) {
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

// Lists and maps are read as they are made: within each other, no deeper
// than kDeepest.
// NOLINTBEGIN(misc-no-recursion)
class Taking {
public:
    explicit Taking(std::string_view bytes) : rest_(bytes) {}

    [[nodiscard]] bool done() const {
        return rest_.empty();
    }

    std::optional<Value> value(int depth) {
        unsigned low = 0;
        const std::optional<Major> major = first(low);
        if (!major || depth > kDeepest) {
            return std::nullopt;
        }
        if (*major == kOther) {
            return other(low);
        }
        const std::optional<std::uint64_t> number = this->number(low);
        if (!number) {
            return std::nullopt;
        }
        switch (*major) {
        case kWhole:
            return Value(*number);
        case kBelowNought:
            // Down to the least that sixty-four bits with a sign hold.
            if (*number > 0x7fffffffffffffffU) {
                return std::nullopt;
            }
            return Value(static_cast<std::int64_t>(~*number));
        case kBytes:
        case kText: {
            const std::optional<std::string_view> run = take(*number);
            if (!run) {
                return std::nullopt;
            }
            return *major == kText ? Value(std::string(*run)) : Value(Bytes{std::string(*run)});
        }
        case kList:
            return list(*number, depth);
        case kMap:
            return map(*number, depth);
        default:
            return std::nullopt;
        }
    }

private:
    // The first byte of an item: its kind, and its low five bits.
    std::optional<Major> first(unsigned& low) {
        if (rest_.empty()) {
            return std::nullopt;
        }
        const auto byte = static_cast<unsigned char>(rest_.front());
        rest_.remove_prefix(1);
        low = byte & 0x1fU;
        return static_cast<Major>(byte >> 5U);
    }

    std::optional<std::string_view> take(std::uint64_t count) {
        if (count > rest_.size()) {
            return std::nullopt;
        }
        const std::string_view run = rest_.substr(0, static_cast<std::size_t>(count));
        rest_.remove_prefix(static_cast<std::size_t>(count));
        return run;
    }

    std::optional<std::uint64_t> following(unsigned count) {
        const std::optional<std::string_view> run = take(count);
        if (!run) {
            return std::nullopt;
        }
        std::uint64_t value = 0;
        for (const char byte : *run) {
            value = (value << 8U) | static_cast<unsigned char>(byte);
        }
        return value;
    }

    // The number that goes with a first byte whose low bits are `low`.
    std::optional<std::uint64_t> number(unsigned low) {
        if (low < kOneByte) {
            return low;
        }
        if (low > kEightBytes) {
            return std::nullopt;
        }
        return following(1U << (low - kOneByte));
    }

    std::optional<Value> other(unsigned low) {
        if (low == kFalse || low == kTrue) {
            return Value(low == kTrue);
        }
        if (low == kNull) {
            return Value(Nothing{});
        }
        if (low < kTwoBytes || low > kEightBytes) {
            return std::nullopt;
        }
        const std::optional<std::uint64_t> bits = following(1U << (low - kOneByte));
        if (!bits) {
            return std::nullopt;
        }
        if (low == kTwoBytes) {
            return Value(from_half(*bits));
        }
        if (low == kFourBytes) {
            return Value(std::bit_cast<float>(static_cast<std::uint32_t>(*bits)));
        }
        return Value(std::bit_cast<double>(*bits));
    }

    std::optional<Value> list(std::uint64_t count, int depth) {
        List list;
        for (std::uint64_t item = 0; item < count; ++item) {
            std::optional<Value> read = value(depth + 1);
            if (!read) {
                return std::nullopt;
            }
            list.items.push_back(std::move(*read));
        }
        return Value(std::move(list));
    }

    std::optional<Value> map(std::uint64_t count, int depth) {
        Map map;
        for (std::uint64_t field = 0; field < count; ++field) {
            unsigned low = 0;
            const std::optional<Major> major = first(low);
            const std::optional<std::uint64_t> length = major == kText ? number(low) : std::nullopt;
            const std::optional<std::string_view> name = length ? take(*length) : std::nullopt;
            if (!name || map.find(*name) != nullptr) {
                return std::nullopt;
            }
            std::optional<Value> read = value(depth + 1);
            if (!read) {
                return std::nullopt;
            }
            map.set(std::string(*name), std::move(*read));
        }
        return Value(std::move(map));
    }

    std::string_view rest_;
};
// NOLINTEND(misc-no-recursion)

} // namespace

std::string cbor_of(const Value& value) {
    std::string out;
    put(out, value);
    return out;
}

std::optional<Value> value_of_cbor(std::string_view bytes) {
    Taking taking(bytes);
    std::optional<Value> value = taking.value(0);
    if (!value || !taking.done()) {
        return std::nullopt;
    }
    return value;
}

} // namespace record
