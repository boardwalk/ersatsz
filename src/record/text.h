#pragma once

#include "record/value.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

// Values as text, for people: to look at what is kept, and to write it by
// hand. It is the notation RFC 8949 gives for showing CBOR, as far as a
// value here needs it:
//
//   null   true   false              nothing, and the truths
//   42   -7                          whole numbers
//   1.5   -0.0   1e+20   NaN         real numbers of four bytes: always
//   Infinity   -Infinity             with a point or an exponent, or named
//   1.5_3                            a real number of eight bytes
//   "text, with \" \\ \n \t \u0007"  text
//   h'00ff'                          bytes, in hexadecimal
//   [1, "two", [3]]                  a list
//   {"name": 1, "other": [2]}        a map
//
// A value written as text and read back is the same value, bit for bit,
// but for a real number that is not a number, which comes back as the
// usual one.
namespace record {

// A value as text. One too long for a line is spread over several, each
// part of it on a line of its own, two spaces further in; `indent` is how
// far in the value itself begins.
[[nodiscard]] std::string text_of(const Value& value, std::size_t indent = 0);

// Reads a value from the front of some text, past any space before it,
// and leaves `text` as what comes after. Nothing if no value begins there.
[[nodiscard]] std::optional<Value> take_value(std::string_view& text);

// The value some text is, if it is one value and nothing more but space.
[[nodiscard]] std::optional<Value> value_of_text(std::string_view text);

} // namespace record
