#pragma once

#include "store/store.h"

#include <string>
#include <string_view>

// A store as text, and back: for people to look at what is kept, to change
// it by hand, and to carry a store from one place to another.
//
// A dump is the store's keys in order, each with its value after a colon,
// both written as record/text.h writes values, the key as text:
//
//   "player/0000000001": {"keys": [65536], "number": 1}
//   "world/unlocked": {"taken": [65536], "opened": []}
//
// A value that is not CBOR is shown as its bytes, after the word raw:
//
//   "odd": raw h'00ff'
namespace store {

// A value as a dump shows it: as text if it is CBOR, and as its bytes after
// the word raw if it is not.
[[nodiscard]] std::string shown(std::string_view value);

// Every key of a store that begins with `prefix`, with its value, as text.
[[nodiscard]] std::string dump(Store& store, std::string_view prefix = "");

// Gives a store, as one batch, every key and value of a dump, in place of
// any value a key had; keys the dump has not got are left as they are.
// False, and `why` says where if it is given, if the text is not a dump:
// then nothing is given.
[[nodiscard]] bool load(Store& store, std::string_view text, std::string* why = nullptr);

} // namespace store
