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
// High, because files are sealed rarely, and it does not slow unsealing.
constexpr int kCompressionLevel = 19;
constexpr unsigned long long kMaxUnsealedSize = 4ULL << 30U;

const std::uint8_t* get_bytes(std::string_view text) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes are read as bytes.
    return reinterpret_cast<const std::uint8_t*>(text.data());
}

std::uint8_t* get_bytes(std::string& text) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes are written as bytes.
    return reinterpret_cast<std::uint8_t*>(text.data());
}

} // namespace

std::string compute_hash(std::string_view plain) {
    std::array<std::uint8_t, kHashSize> hash{};
    crypto_blake2b(hash.data(), hash.size(), get_bytes(plain), plain.size());
    std::string text;
    text.reserve(2 * kHashSize);
    for (const std::uint8_t byte : hash) {
        text.push_back("0123456789abcdef"[byte >> 4U]);
        text.push_back("0123456789abcdef"[byte & 0xFU]);
    }
    return text;
}

std::string seal(std::string_view plain) {
    std::string compressed(ZSTD_compressBound(plain.size()), '\0');
    const std::size_t size = ZSTD_compress(compressed.data(), compressed.size(), plain.data(),
                                           plain.size(), kCompressionLevel);
    if (ZSTD_isError(size) != 0) {
        return {};
    }
    compressed.resize(size);

    std::string sealed_text(kNonceSize + compressed.size() + kMacSize, '\0');
    std::uint8_t* nonce = get_bytes(sealed_text);
    std::random_device device;
    for (std::size_t index = 0; index < kNonceSize; ++index) {
        nonce[index] = static_cast<std::uint8_t>(device());
    }
    std::uint8_t* text = nonce + kNonceSize;
    crypto_aead_lock(text, text + compressed.size(), kKey.data(), nonce, nullptr, 0,
                     get_bytes(compressed), compressed.size());
    return sealed_text;
}

std::optional<std::string> unseal(std::string_view sealed) {
    if (sealed.size() < kNonceSize + kMacSize) {
        return std::nullopt;
    }
    const std::uint8_t* nonce = get_bytes(sealed);
    const std::size_t length = sealed.size() - kNonceSize - kMacSize;
    const std::uint8_t* text = nonce + kNonceSize;
    std::string compressed(length, '\0');
    if (crypto_aead_unlock(get_bytes(compressed), text + length, kKey.data(), nonce, nullptr, 0,
                           text, length) != 0) {
        return std::nullopt;
    }
    const unsigned long long size = ZSTD_getFrameContentSize(compressed.data(), compressed.size());
    if (size == ZSTD_CONTENTSIZE_UNKNOWN || size == ZSTD_CONTENTSIZE_ERROR ||
        size > kMaxUnsealedSize) {
        return std::nullopt;
    }
    std::string plain(static_cast<std::size_t>(size), '\0');
    const std::size_t sealed_text =
        ZSTD_decompress(plain.data(), plain.size(), compressed.data(), compressed.size());
    if (ZSTD_isError(sealed_text) != 0 || sealed_text != plain.size()) {
        return std::nullopt;
    }
    return plain;
}

} // namespace seal
