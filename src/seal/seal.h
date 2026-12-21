// Files made fit to be put where anyone may fetch them: compressed, then
// locked with the key every copy of the game has (key.h), so that only the
// game can open them; and named by the hash of what is in them, so that
// what is fetched is known to be what was meant.
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace seal {

// The hash of `bytes`, written as 64 hexadecimal letters: BLAKE2b, 32 bytes.
// What a fetched file is named by, and known by.
[[nodiscard]] std::string hash_of(std::string_view bytes);

// `plain` compressed (Zstandard), then locked (XChaCha20-Poly1305) behind a
// nonce of its own: the nonce, what was locked, then what proves it.
[[nodiscard]] std::string sealed(std::string_view plain);

// What `sealed` was made from; nothing if it was not made with the key, or
// has been changed since, or does not open into what it says it holds.
[[nodiscard]] std::optional<std::string> opened(std::string_view sealed);

} // namespace seal
