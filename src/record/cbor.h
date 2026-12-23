#pragma once

#include "record/value.h"

#include <optional>
#include <string>
#include <string_view>

// Values as CBOR (RFC 8949). docs/saved-world.md has the details.
namespace record {

// The same value always gives the same bytes.
[[nodiscard]] std::string write_cbor(const Value& value);

// Returns nothing if this is not exactly one valid value.
[[nodiscard]] std::optional<Value> read_cbor(std::string_view bytes);

} // namespace record
