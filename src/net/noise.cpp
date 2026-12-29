#include "net/noise.h"

#include <monocypher.h>

#include <algorithm>
#include <cstring>
#include <random>
#include <utility>

namespace net {

namespace {

using Hash = std::array<std::uint8_t, 64>;

constexpr std::string_view kProtocolName = "Noise_XX_25519_ChaChaPoly_BLAKE2b";
constexpr std::size_t kSealSize = 16;
constexpr std::size_t kBlockSize = 128;

const std::uint8_t* get_bytes(std::string_view text) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return reinterpret_cast<const std::uint8_t*>(text.data());
}

std::uint8_t* get_bytes(std::string& text) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return reinterpret_cast<std::uint8_t*>(text.data());
}

template <std::size_t Size> std::string_view get_text(const std::array<std::uint8_t, Size>& bytes) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

Hash compute_hash(std::string_view first, std::string_view second = {}) {
    Hash hash{};
    crypto_blake2b_ctx blake;
    crypto_blake2b_init(&blake, hash.size());
    crypto_blake2b_update(&blake, get_bytes(first), first.size());
    crypto_blake2b_update(&blake, get_bytes(second), second.size());
    crypto_blake2b_final(&blake, hash.data());
    return hash;
}

// HMAC from RFC 2104, with BLAKE2b.
Hash compute_hmac(const Hash& key, std::string_view first, std::string_view second = {}) {
    std::array<std::uint8_t, kBlockSize> inner{};
    std::array<std::uint8_t, kBlockSize> outer{};
    for (std::size_t index = 0; index < kBlockSize; ++index) {
        const std::uint8_t byte = index < key.size() ? key[index] : std::uint8_t{0};
        inner[index] = byte ^ std::uint8_t{0x36};
        outer[index] = byte ^ std::uint8_t{0x5c};
    }
    const Hash inner_hash = compute_hash(get_text(inner), std::string(first) + std::string(second));
    const Hash hash = compute_hash(get_text(outer), get_text(inner_hash));
    crypto_wipe(inner.data(), inner.size());
    crypto_wipe(outer.data(), outer.size());
    return hash;
}

std::array<std::uint8_t, 12> make_nonce(std::uint64_t number) {
    std::array<std::uint8_t, 12> nonce{};
    for (std::size_t index = 0; index < 8; ++index) {
        nonce.at(4 + index) = static_cast<std::uint8_t>((number >> (8U * index)) & 0xFFU);
    }
    return nonce;
}

Key get_first_half(const Hash& hash) {
    Key key{};
    std::copy_n(hash.begin(), key.size(), key.begin());
    return key;
}

} // namespace

KeyPair make_key_pair(const Key& secret) {
    KeyPair pair{.secret = secret, .public_key = {}};
    crypto_x25519_public_key(pair.public_key.data(), pair.secret.data());
    return pair;
}

Key generate_random_key() {
    // Not a seeded generator, which could be guessed.
    std::random_device device;
    Key key{};
    for (std::size_t index = 0; index < key.size(); index += 4) {
        const std::uint32_t number = device();
        for (std::size_t byte = 0; byte < 4; ++byte) {
            key.at(index + byte) = static_cast<std::uint8_t>((number >> (8U * byte)) & 0xFFU);
        }
    }
    return key;
}

std::string format_key(const Key& key) {
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string text;
    for (const std::uint8_t byte : key) {
        text.push_back(kDigits[byte >> 4U]);
        text.push_back(kDigits[byte & 0xFU]);
    }
    return text;
}

std::optional<Key> parse_key(std::string_view text) {
    // The end of a line, which an editor may have changed.
    text = text.substr(0, text.find_last_not_of(" \t\r\n") + 1);
    Key key{};
    if (text.size() != key.size() * 2) {
        return std::nullopt;
    }
    const auto parse_digit = [](char character) -> int {
        if (character >= '0' && character <= '9') {
            return character - '0';
        }
        if (character >= 'a' && character <= 'f') {
            return character - 'a' + 10;
        }
        return -1;
    };
    for (std::size_t index = 0; index < key.size(); ++index) {
        const int high = parse_digit(text[index * 2]);
        const int low = parse_digit(text[(index * 2) + 1]);
        if (high < 0 || low < 0) {
            return std::nullopt;
        }
        key.at(index) = static_cast<std::uint8_t>((high * 16) + low);
    }
    return key;
}

std::string seal(const Key& key, std::uint64_t number, std::string_view associated,
                 std::string_view plain) {
    std::string sealed(plain.size() + kSealSize, '\0');
    const std::array<std::uint8_t, 12> nonce = make_nonce(number);
    crypto_aead_ctx cipher;
    crypto_aead_init_ietf(&cipher, key.data(), nonce.data());
    crypto_aead_write(&cipher, get_bytes(sealed), get_bytes(sealed) + plain.size(),
                      get_bytes(associated), associated.size(), get_bytes(plain), plain.size());
    crypto_wipe(&cipher, sizeof(cipher));
    return sealed;
}

std::optional<std::string> unseal(const Key& key, std::uint64_t number, std::string_view associated,
                                  std::string_view sealed) {
    if (sealed.size() < kSealSize) {
        return std::nullopt;
    }
    std::string plain(sealed.size() - kSealSize, '\0');
    const std::array<std::uint8_t, 12> nonce = make_nonce(number);
    crypto_aead_ctx cipher;
    crypto_aead_init_ietf(&cipher, key.data(), nonce.data());
    const int error =
        crypto_aead_read(&cipher, get_bytes(plain), get_bytes(sealed) + plain.size(),
                         get_bytes(associated), associated.size(), get_bytes(sealed), plain.size());
    crypto_wipe(&cipher, sizeof(cipher));
    return error == 0 ? std::optional(std::move(plain)) : std::nullopt;
}

Handshake::Handshake(bool initiator, const KeyPair& own, const Key& ephemeral,
                     std::string_view prologue)
    : initiator_(initiator), own_(own), ephemeral_(make_key_pair(ephemeral)) {
    // Noise uses the name itself, because it is shorter than a hash.
    std::ranges::copy(kProtocolName, hash_.begin());
    chaining_key_ = hash_;
    mix_hash(prologue);
}

Handshake::~Handshake() {
    crypto_wipe(own_.secret.data(), own_.secret.size());
    crypto_wipe(ephemeral_.secret.data(), ephemeral_.secret.size());
    crypto_wipe(chaining_key_.data(), chaining_key_.size());
    if (cipher_key_) {
        crypto_wipe(cipher_key_->data(), cipher_key_->size());
    }
}

void Handshake::mix_hash(std::string_view data) {
    hash_ = compute_hash(get_text(hash_), data);
}

void Handshake::mix_key(const Key& secret, const Key& public_key) {
    Key shared{};
    crypto_x25519(shared.data(), secret.data(), public_key.data());
    Hash temporary = compute_hmac(chaining_key_, get_text(shared));
    chaining_key_ = compute_hmac(temporary, "\x01");
    const Hash second = compute_hmac(temporary, get_text(chaining_key_), "\x02");
    cipher_key_ = get_first_half(second);
    next_nonce_ = 0;
    crypto_wipe(shared.data(), shared.size());
    crypto_wipe(temporary.data(), temporary.size());
}

std::string Handshake::seal_and_hash(std::string_view plain) {
    std::string sealed = cipher_key_ ? seal(*cipher_key_, next_nonce_++, get_text(hash_), plain)
                                     : std::string(plain);
    mix_hash(sealed);
    return sealed;
}

std::optional<std::string> Handshake::unseal_and_hash(std::string_view sealed) {
    std::optional<std::string> plain =
        cipher_key_ ? unseal(*cipher_key_, next_nonce_++, get_text(hash_), sealed)
                    : std::string(sealed);
    mix_hash(sealed);
    return plain;
}

std::string Handshake::write(std::string_view payload) {
    std::string message;
    // The messages in Noise's notation: -> e; <- e, ee, s, es; -> s, se.
    const bool is_my_turn = (step_ % 2 == 0) == initiator_;
    if (failed_ || step_ >= 3 || !is_my_turn) {
        failed_ = true;
        return message;
    }
    if (step_ == 0 || step_ == 1) {
        message += get_text(ephemeral_.public_key);
        mix_hash(get_text(ephemeral_.public_key));
    }
    if (step_ == 1) {
        mix_key(ephemeral_.secret, their_ephemeral_);
        message += seal_and_hash(get_text(own_.public_key));
        mix_key(own_.secret, their_ephemeral_);
    }
    if (step_ == 2) {
        message += seal_and_hash(get_text(own_.public_key));
        mix_key(own_.secret, their_ephemeral_);
    }
    message += seal_and_hash(payload);
    step_ += 1;
    return message;
}

std::optional<std::string> Handshake::read(std::string_view message) {
    const bool is_their_turn = (step_ % 2 == 0) != initiator_;
    const auto take = [&](std::size_t count) {
        const std::string_view part = message.substr(0, std::min(count, message.size()));
        message.remove_prefix(part.size());
        return part;
    };
    const auto copy_key = [](std::string_view part, Key& key) {
        if (part.size() != key.size()) {
            return false;
        }
        std::memcpy(key.data(), part.data(), key.size());
        return true;
    };
    bool valid = !failed_ && step_ < 3 && is_their_turn;
    if (valid && (step_ == 0 || step_ == 1)) {
        const std::string_view ephemeral = take(their_ephemeral_.size());
        valid = copy_key(ephemeral, their_ephemeral_);
        mix_hash(ephemeral);
    }
    if (valid && step_ == 1) {
        mix_key(ephemeral_.secret, their_ephemeral_);
    }
    if (valid && (step_ == 1 || step_ == 2)) {
        const std::optional<std::string> their_key =
            unseal_and_hash(take(their_key_.size() + kSealSize));
        valid = their_key && copy_key(*their_key, their_key_);
        if (valid) {
            // This is "es" for the initiator, and "se" for the other end.
            mix_key(ephemeral_.secret, their_key_);
        }
    }
    std::optional<std::string> payload = valid ? unseal_and_hash(message) : std::nullopt;
    if (!payload) {
        failed_ = true;
        return std::nullopt;
    }
    step_ += 1;
    return payload;
}

Handshake::Keys Handshake::make_keys() const {
    Hash temporary = compute_hmac(chaining_key_, {});
    const Hash first = compute_hmac(temporary, "\x01");
    const Hash second = compute_hmac(temporary, get_text(first), "\x02");
    crypto_wipe(temporary.data(), temporary.size());
    // The first key is for the initiator to send with.
    return initiator_ ? Keys{.sending = get_first_half(first), .receiving = get_first_half(second)}
                      : Keys{.sending = get_first_half(second), .receiving = get_first_half(first)};
}

} // namespace net
