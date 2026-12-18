#pragma once

#include "record/value.h"

#include <optional>
#include <string>
#include <string_view>

// Values as bytes: CBOR, the Concise Binary Object Representation of RFC
// 8949, which other programs read and write too.
//
// A value is always written the same way, by the RFC's rules for that:
// every number and length in as few bytes as hold it, a map's names in
// their order, nothing of a length left to be found by reading on. A real
// number is written at the width it was given, four bytes or eight, and
// never narrower.
//
// What is read is CBOR of the kinds a value has, however another program
// wrote it: numbers and lengths in more bytes than they need, names in any
// order, real numbers in two bytes. Not read, since no value here is one:
// a tag, a map with a name that is not text or that comes twice, a whole
// number below what sixty-four bits with a sign hold, a list, a map or
// some text with no length given, and CBOR's undefined.
namespace record {

[[nodiscard]] std::string cbor_of(const Value& value);

// The value some bytes are, if they are one value and nothing more.
[[nodiscard]] std::optional<Value> value_of_cbor(std::string_view bytes);

} // namespace record
