#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// Keys, sealing and the handshake: Noise_XX_25519_ChaChaPoly_BLAKE2b, from the
// Noise framework (noiseprotocol.org, revision 34). docs/network.md explains
// what it is for.
namespace net {

using Key = std::array<std::uint8_t, 32>;

struct KeyPair {
    Key secret{};
    Key public_key{};
};

[[nodiscard]] KeyPair make_key_pair(const Key& secret);

// From the system's secure random numbers.
[[nodiscard]] Key generate_random_key();

// As 64 hexadecimal digits.
[[nodiscard]] std::string format_key(const Key& key);
[[nodiscard]] std::optional<Key> parse_key(std::string_view text);

// `associated` is not sealed, but must be the same to unseal. Never use a
// number twice with the same key.
[[nodiscard]] std::string seal(const Key& key, std::uint64_t number, std::string_view associated,
                               std::string_view plain);
// Returns nothing if anything was changed, or the key is wrong.
[[nodiscard]] std::optional<std::string>
unseal(const Key& key, std::uint64_t number, std::string_view associated, std::string_view sealed);

// One end of the handshake. The initiator writes, reads and writes. Payloads
// are sealed, except in the first message.
class Handshake {
public:
    // Use a new `ephemeral` key every time. Both ends must have the same
    // `prologue`.
    Handshake(bool initiator, const KeyPair& own, const Key& ephemeral, std::string_view prologue);
    // Wipes the secrets.
    ~Handshake();
    Handshake(const Handshake&) = default;
    Handshake& operator=(const Handshake&) = default;
    Handshake(Handshake&&) = default;
    Handshake& operator=(Handshake&&) = default;

    [[nodiscard]] std::string write(std::string_view payload = {});
    // Returns the payload. If the message is invalid, returns nothing, and the
    // handshake has failed.
    [[nodiscard]] std::optional<std::string> read(std::string_view message);

    [[nodiscard]] bool is_done() const {
        return step_ == 3 && !failed_;
    }
    // Use these three only when it is done.
    [[nodiscard]] const Key& get_their_key() const {
        return their_key_;
    }
    struct Keys {
        Key sending{};
        Key receiving{};
    };
    [[nodiscard]] Keys make_keys() const;
    [[nodiscard]] const std::array<std::uint8_t, 64>& get_hash() const {
        return hash_;
    }

    // Sizes of the messages without a payload.
    static constexpr std::size_t kFirstSize = 32;
    static constexpr std::size_t kSecondSize = 32 + 48 + 16;
    static constexpr std::size_t kThirdSize = 48 + 16;

private:
    using Hash = std::array<std::uint8_t, 64>;

    void mix_hash(std::string_view data);
    void mix_key(const Key& secret, const Key& public_key);
    [[nodiscard]] std::string seal_and_hash(std::string_view plain);
    [[nodiscard]] std::optional<std::string> unseal_and_hash(std::string_view sealed);

    bool initiator_;
    KeyPair own_;
    KeyPair ephemeral_;
    Key their_key_{};
    Key their_ephemeral_{};
    Hash hash_{};
    Hash chaining_key_{};
    std::optional<Key> cipher_key_;
    std::uint64_t next_nonce_ = 0;
    int step_ = 0;
    bool failed_ = false;
};

} // namespace net
