#include "net/noise.h"

#include <monocypher.h>

#include <algorithm>
#include <cstring>
#include <random>
#include <utility>

namespace net {

namespace {

using Hash = std::array<std::uint8_t, 64>;

constexpr std::string_view kName = "Noise_XX_25519_ChaChaPoly_BLAKE2b";
constexpr std::size_t kSeal = 16;
constexpr std::size_t kBlock = 128;

const std::uint8_t* bytes_of(std::string_view text) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return reinterpret_cast<const std::uint8_t*>(text.data());
}

std::uint8_t* bytes_of(std::string& text) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return reinterpret_cast<std::uint8_t*>(text.data());
}

template <std::size_t Size> std::string_view text_of(const std::array<std::uint8_t, Size>& bytes) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

Hash hashed(std::string_view first, std::string_view second = {}) {
    Hash hash{};
    crypto_blake2b_ctx blake;
    crypto_blake2b_init(&blake, hash.size());
    crypto_blake2b_update(&blake, bytes_of(first), first.size());
    crypto_blake2b_update(&blake, bytes_of(second), second.size());
    crypto_blake2b_final(&blake, hash.data());
    return hash;
}

// HMAC, as RFC 2104 has it, with BLAKE2b: what Noise makes keys with.
Hash hmac(const Hash& key, std::string_view first, std::string_view second = {}) {
    std::array<std::uint8_t, kBlock> inner{};
    std::array<std::uint8_t, kBlock> outer{};
    for (std::size_t at = 0; at < kBlock; ++at) {
        const std::uint8_t part = at < key.size() ? key[at] : std::uint8_t{0};
        inner[at] = part ^ std::uint8_t{0x36};
        outer[at] = part ^ std::uint8_t{0x5c};
    }
    const Hash within = hashed(text_of(inner), std::string(first) + std::string(second));
    const Hash made = hashed(text_of(outer), text_of(within));
    crypto_wipe(inner.data(), inner.size());
    crypto_wipe(outer.data(), outer.size());
    return made;
}

// The nonce Noise gives ChaCha20-Poly1305: four noughts and the number,
// lowest byte first.
std::array<std::uint8_t, 12> nonce_of(std::uint64_t number) {
    std::array<std::uint8_t, 12> nonce{};
    for (std::size_t at = 0; at < 8; ++at) {
        nonce.at(4 + at) = static_cast<std::uint8_t>((number >> (8U * at)) & 0xFFU);
    }
    return nonce;
}

Key first_half(const Hash& hash) {
    Key key{};
    std::copy_n(hash.begin(), key.size(), key.begin());
    return key;
}

} // namespace

KeyPair keys_of(const Key& secret) {
    KeyPair pair{.secret = secret, .shown = {}};
    crypto_x25519_public_key(pair.shown.data(), pair.secret.data());
    return pair;
}

Key random_key() {
    // The machine's own source of chance, not a made-up one seeded from it.
    std::random_device machine;
    Key key{};
    for (std::size_t at = 0; at < key.size(); at += 4) {
        const std::uint32_t some = machine();
        for (std::size_t part = 0; part < 4; ++part) {
            key.at(at + part) = static_cast<std::uint8_t>((some >> (8U * part)) & 0xFFU);
        }
    }
    return key;
}

std::string written(const Key& key) {
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string text;
    for (const std::uint8_t byte : key) {
        text.push_back(kDigits[byte >> 4U]);
        text.push_back(kDigits[byte & 0xFU]);
    }
    return text;
}

std::optional<Key> key_of(std::string_view written) {
    Key key{};
    if (written.size() != key.size() * 2) {
        return std::nullopt;
    }
    const auto digit = [](char letter) -> int {
        if (letter >= '0' && letter <= '9') {
            return letter - '0';
        }
        if (letter >= 'a' && letter <= 'f') {
            return letter - 'a' + 10;
        }
        return -1;
    };
    for (std::size_t at = 0; at < key.size(); ++at) {
        const int high = digit(written[at * 2]);
        const int low = digit(written[(at * 2) + 1]);
        if (high < 0 || low < 0) {
            return std::nullopt;
        }
        key.at(at) = static_cast<std::uint8_t>((high * 16) + low);
    }
    return key;
}

std::string seal(const Key& key, std::uint64_t number, std::string_view with,
                 std::string_view plain) {
    std::string sealed(plain.size() + kSeal, '\0');
    const std::array<std::uint8_t, 12> nonce = nonce_of(number);
    crypto_aead_ctx cipher;
    crypto_aead_init_ietf(&cipher, key.data(), nonce.data());
    crypto_aead_write(&cipher, bytes_of(sealed), bytes_of(sealed) + plain.size(), bytes_of(with),
                      with.size(), bytes_of(plain), plain.size());
    crypto_wipe(&cipher, sizeof(cipher));
    return sealed;
}

std::optional<std::string> unseal(const Key& key, std::uint64_t number, std::string_view with,
                                  std::string_view sealed) {
    if (sealed.size() < kSeal) {
        return std::nullopt;
    }
    std::string plain(sealed.size() - kSeal, '\0');
    const std::array<std::uint8_t, 12> nonce = nonce_of(number);
    crypto_aead_ctx cipher;
    crypto_aead_init_ietf(&cipher, key.data(), nonce.data());
    const int wrong = crypto_aead_read(&cipher, bytes_of(plain), bytes_of(sealed) + plain.size(),
                                       bytes_of(with), with.size(), bytes_of(sealed), plain.size());
    crypto_wipe(&cipher, sizeof(cipher));
    return wrong == 0 ? std::optional(std::move(plain)) : std::nullopt;
}

Handshake::Handshake(bool begins, const KeyPair& own, const Key& passing, std::string_view before)
    : begins_(begins), own_(own), passing_(keys_of(passing)) {
    // The name is shorter than a hash: it is the hash, with noughts after.
    std::ranges::copy(kName, hash_.begin());
    chain_ = hash_;
    mix_hash(before);
}

Handshake::~Handshake() {
    crypto_wipe(own_.secret.data(), own_.secret.size());
    crypto_wipe(passing_.secret.data(), passing_.secret.size());
    crypto_wipe(chain_.data(), chain_.size());
    if (key_) {
        crypto_wipe(key_->data(), key_->size());
    }
}

void Handshake::mix_hash(std::string_view data) {
    hash_ = hashed(text_of(hash_), data);
}

// Takes what two keys come to between them into the keys to come.
void Handshake::mix_key(const Key& secret, const Key& shown) {
    Key between{};
    crypto_x25519(between.data(), secret.data(), shown.data());
    Hash temp = hmac(chain_, text_of(between));
    chain_ = hmac(temp, "\x01");
    const Hash second = hmac(temp, text_of(chain_), "\x02");
    key_ = first_half(second);
    used_ = 0;
    crypto_wipe(between.data(), between.size());
    crypto_wipe(temp.data(), temp.size());
}

std::string Handshake::seal_and_hash(std::string_view plain) {
    std::string sealed = key_ ? seal(*key_, used_++, text_of(hash_), plain) : std::string(plain);
    mix_hash(sealed);
    return sealed;
}

std::optional<std::string> Handshake::unseal_and_hash(std::string_view sealed) {
    std::optional<std::string> plain =
        key_ ? unseal(*key_, used_++, text_of(hash_), sealed) : std::string(sealed);
    mix_hash(sealed);
    return plain;
}

std::string Handshake::write(std::string_view beside) {
    std::string message;
    // -> e;  <- e, ee, s, es;  -> s, se.
    const bool mine = (step_ % 2 == 0) == begins_;
    if (failed_ || step_ >= 3 || !mine) {
        failed_ = true;
        return message;
    }
    if (step_ == 0 || step_ == 1) {
        message += text_of(passing_.shown);
        mix_hash(text_of(passing_.shown));
    }
    if (step_ == 1) {
        mix_key(passing_.secret, their_passing_);
        message += seal_and_hash(text_of(own_.shown));
        mix_key(own_.secret, their_passing_);
    }
    if (step_ == 2) {
        message += seal_and_hash(text_of(own_.shown));
        mix_key(own_.secret, their_passing_);
    }
    message += seal_and_hash(beside);
    step_ += 1;
    return message;
}

std::optional<std::string> Handshake::read(std::string_view message) {
    const bool theirs = (step_ % 2 == 0) != begins_;
    const auto take = [&](std::size_t count) {
        const std::string_view part = message.substr(0, std::min(count, message.size()));
        message.remove_prefix(part.size());
        return part;
    };
    const auto key_from = [](std::string_view part, Key& key) {
        if (part.size() != key.size()) {
            return false;
        }
        std::memcpy(key.data(), part.data(), key.size());
        return true;
    };
    bool good = !failed_ && step_ < 3 && theirs;
    if (good && (step_ == 0 || step_ == 1)) {
        const std::string_view passing = take(their_passing_.size());
        good = key_from(passing, their_passing_);
        mix_hash(passing);
    }
    if (good && step_ == 1) {
        mix_key(passing_.secret, their_passing_);
    }
    if (good && (step_ == 1 || step_ == 2)) {
        const std::optional<std::string> own = unseal_and_hash(take(their_own_.size() + kSeal));
        good = own && key_from(*own, their_own_);
        if (good) {
            // es, to the one that began; se, to the one that did not.
            mix_key(passing_.secret, their_own_);
        }
    }
    std::optional<std::string> beside = good ? unseal_and_hash(message) : std::nullopt;
    if (!beside) {
        failed_ = true;
        return std::nullopt;
    }
    step_ += 1;
    return beside;
}

Handshake::Keys Handshake::keys() const {
    Hash temp = hmac(chain_, {});
    const Hash first = hmac(temp, "\x01");
    const Hash second = hmac(temp, text_of(first), "\x02");
    crypto_wipe(temp.data(), temp.size());
    // The first is the beginner's to send with.
    return begins_ ? Keys{.sending = first_half(first), .receiving = first_half(second)}
                   : Keys{.sending = first_half(second), .receiving = first_half(first)};
}

} // namespace net
