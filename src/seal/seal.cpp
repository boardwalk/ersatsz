#include "seal/seal.h"

#include "seal/key.h"

#include "monocypher.h"
#include "zstd.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <random>

namespace seal {
namespace {

constexpr std::size_t kHashSize = 32;
constexpr std::size_t kNonceSize = 24;
constexpr std::size_t kMacSize = 16;
// How hard it is compressed: Zstandard's strongest ordinary level. Sealing
// is rare and opening costs the same at any level.
constexpr int kLevel = 19;
// The most a sealed file may open into: more than anything the game has.
constexpr unsigned long long kMostOpened = 4ULL << 30U;

const std::uint8_t* bytes(std::string_view text) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes are read as bytes.
    return reinterpret_cast<const std::uint8_t*>(text.data());
}

std::uint8_t* bytes(std::string& text) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes are written as bytes.
    return reinterpret_cast<std::uint8_t*>(text.data());
}

} // namespace

std::string hash_of(std::string_view bytes_of) {
    std::array<std::uint8_t, kHashSize> hash{};
    crypto_blake2b(hash.data(), hash.size(), bytes(bytes_of), bytes_of.size());
    std::string written;
    written.reserve(2 * kHashSize);
    for (const std::uint8_t byte : hash) {
        written.push_back("0123456789abcdef"[byte >> 4U]);
        written.push_back("0123456789abcdef"[byte & 0xFU]);
    }
    return written;
}

std::string sealed(std::string_view plain) {
    std::string compressed(ZSTD_compressBound(plain.size()), '\0');
    const std::size_t size =
        ZSTD_compress(compressed.data(), compressed.size(), plain.data(), plain.size(), kLevel);
    if (ZSTD_isError(size) != 0) {
        return {};
    }
    compressed.resize(size);

    std::string made(kNonceSize + compressed.size() + kMacSize, '\0');
    std::uint8_t* nonce = bytes(made);
    std::random_device system;
    for (std::size_t at = 0; at < kNonceSize; ++at) {
        nonce[at] = static_cast<std::uint8_t>(system());
    }
    std::uint8_t* text = nonce + kNonceSize;
    crypto_aead_lock(text, text + compressed.size(), kKey.data(), nonce, nullptr, 0,
                     bytes(compressed), compressed.size());
    return made;
}

std::optional<std::string> opened(std::string_view sealed) {
    if (sealed.size() < kNonceSize + kMacSize) {
        return std::nullopt;
    }
    const std::uint8_t* nonce = bytes(sealed);
    const std::size_t length = sealed.size() - kNonceSize - kMacSize;
    const std::uint8_t* text = nonce + kNonceSize;
    std::string compressed(length, '\0');
    if (crypto_aead_unlock(bytes(compressed), text + length, kKey.data(), nonce, nullptr, 0, text,
                           length) != 0) {
        return std::nullopt;
    }
    const unsigned long long size = ZSTD_getFrameContentSize(compressed.data(), compressed.size());
    if (size == ZSTD_CONTENTSIZE_UNKNOWN || size == ZSTD_CONTENTSIZE_ERROR || size > kMostOpened) {
        return std::nullopt;
    }
    std::string plain(static_cast<std::size_t>(size), '\0');
    const std::size_t made =
        ZSTD_decompress(plain.data(), plain.size(), compressed.data(), compressed.size());
    if (ZSTD_isError(made) != 0 || made != plain.size()) {
        return std::nullopt;
    }
    return plain;
}

} // namespace seal
