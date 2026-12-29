#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// Compresses and encrypts files so that they can be put on a public server.
namespace seal {

// BLAKE2b with 32 bytes, in hexadecimal.
[[nodiscard]] std::string compute_hash(std::string_view plain);

// Zstandard, then XChaCha20-Poly1305. The nonce goes first and the MAC last.
[[nodiscard]] std::string seal(std::string_view plain);

// The most bytes that data of this size can have once it is sealed.
[[nodiscard]] std::uint64_t get_largest_sealed_size(std::uint64_t size);

// Returns nothing if the data was changed, uses another key or has another size.
[[nodiscard]] std::optional<std::string> unseal(std::string_view sealed,
                                                std::uint64_t expected_size);

} // namespace seal
