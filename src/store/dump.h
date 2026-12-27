#pragma once

#include "store/store.h"

#include <expected>
#include <string>
#include <string_view>

// A store as text, to look at, edit or copy. docs/saved-world.md explains the
// format.
namespace store {

// Shows bytes after the word "raw" if the value is not CBOR.
[[nodiscard]] std::string format_value(std::string_view value);

[[nodiscard]] std::string make_dump(const Store& store, std::string_view prefix = "");

// Replaces the values of the keys in the dump, and leaves other keys alone. On
// failure, changes nothing and returns the reason.
[[nodiscard]] std::expected<void, std::string> load_dump(Store& store, std::string_view text);

} // namespace store
