#pragma once

#include <optional>
#include <string>
#include <string_view>

// Compresses and encrypts files so that they can be put on a public server.
namespace seal {

// BLAKE2b with 32 bytes, in hexadecimal.
[[nodiscard]] std::string compute_hash(std::string_view plain);

// Zstandard, then XChaCha20-Poly1305. The nonce goes first and the MAC last.
[[nodiscard]] std::string seal(std::string_view plain);

// Returns nothing if the data was changed or uses another key.
[[nodiscard]] std::optional<std::string> unseal(std::string_view sealed);

} // namespace seal
