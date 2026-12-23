#pragma once

#include "record/value.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

// Values as text for people, in the notation of RFC 8949. docs/saved-world.md
// has a table.
namespace record {

// Lists and maps that do not fit on one line are split over several, indented
// by `indent` and two spaces more.
[[nodiscard]] std::string write_text(const Value& value, std::size_t indent = 0);

// Reads a value from the start of `text` and removes it.
[[nodiscard]] std::optional<Value> take_value(std::string_view& text);

// Returns nothing if this is not exactly one valid value.
[[nodiscard]] std::optional<Value> read_text(std::string_view text);

} // namespace record
