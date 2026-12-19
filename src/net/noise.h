#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// How two ends of the transport come to share keys nobody else has, and
// seal what they send with them: the Noise framework's XX pattern, with
// X25519, ChaCha20-Poly1305 and BLAKE2b (noiseprotocol.org, revision 34;
// "Noise_XX_25519_ChaChaPoly_BLAKE2b"). The arithmetic is Monocypher's.
//
// Each end has a pair of keys of its own that it keeps: one secret, and one
// to give out, which is who it is. Neither need know the other's
// beforehand. In three messages, one each way and a third, they give each
// other their keys, sealed from anyone listening, and end with two keys to
// seal with, one for each way, that only they could have made: someone in
// between who is neither of them comes away with nothing, and an end that
// has not the secret that goes with the key it gives cannot finish.
namespace net {

using Key = std::array<std::uint8_t, 32>;

// An end's own keys: the secret one, and the one it gives out.
struct KeyPair {
    Key secret{};
    Key shown{};
};

// The pair that a secret is of: thirty-two bytes nobody could guess.
[[nodiscard]] KeyPair keys_of(const Key& secret);

// Bytes nobody could guess, from the machine.
[[nodiscard]] Key random_key();

// A key written out, and read back: sixty-four letters. Nothing if it is
// not one.
[[nodiscard]] std::string written(const Key& key);
[[nodiscard]] std::optional<Key> key_of(std::string_view written);

// Seals some bytes with a key and a number: nobody without the key can
// read them, or change them or what goes `with` them, which is not sealed
// but must be the same when they are opened. Sixteen bytes longer than
// what was sealed. A number is used once with a key and never again.
[[nodiscard]] std::string seal(const Key& key, std::uint64_t number, std::string_view with,
                               std::string_view plain);
// What was sealed: nothing if it was not sealed with that key, that number
// and that beside it, or has been changed.
[[nodiscard]] std::optional<std::string> unseal(const Key& key, std::uint64_t number,
                                                std::string_view with, std::string_view sealed);

// One end of the three messages. The end that begins writes the first,
// reads the second and writes the third; the other reads, writes and
// reads. Each may carry some bytes of the end's own beside the keys: those
// of the first are not sealed, and those after are.
class Handshake {
public:
    // `own` is the end's own keys; `passing` is a secret made for this once
    // and never used again; `before` is what both ends know beforehand and
    // must agree on, or nothing comes of it.
    Handshake(bool begins, const KeyPair& own, const Key& passing, std::string_view before);
    // What it kept secret is wiped.
    ~Handshake();
    Handshake(const Handshake&) = default;
    Handshake& operator=(const Handshake&) = default;
    Handshake(Handshake&&) = default;
    Handshake& operator=(Handshake&&) = default;

    // The end's next message, carrying `beside`.
    [[nodiscard]] std::string write(std::string_view beside = {});
    // Takes the other end's next message: what it carried, or nothing if
    // the message is not right, and then nothing more comes of this.
    [[nodiscard]] std::optional<std::string> read(std::string_view message);

    // Whether all three have gone: then there are the other end's key, the
    // two keys to seal with, and a number that only this exchange has.
    [[nodiscard]] bool done() const {
        return step_ == 3 && !failed_;
    }
    [[nodiscard]] const Key& theirs() const {
        return their_own_;
    }
    struct Keys {
        Key sending{};
        Key receiving{};
    };
    [[nodiscard]] Keys keys() const;
    [[nodiscard]] const std::array<std::uint8_t, 64>& hash() const {
        return hash_;
    }

    // How long each message is with nothing beside the keys.
    static constexpr std::size_t kFirst = 32;
    static constexpr std::size_t kSecond = 32 + 48 + 16;
    static constexpr std::size_t kThird = 48 + 16;

private:
    using Hash = std::array<std::uint8_t, 64>;

    void mix_hash(std::string_view data);
    void mix_key(const Key& secret, const Key& shown);
    [[nodiscard]] std::string seal_and_hash(std::string_view plain);
    [[nodiscard]] std::optional<std::string> unseal_and_hash(std::string_view sealed);

    bool begins_;
    KeyPair own_;
    KeyPair passing_;
    Key their_own_{};
    Key their_passing_{};
    // What the exchange has come to: its hash, the key the next keys are
    // made from, the key to seal with now if there is one yet, and how
    // many times that has been used.
    Hash hash_{};
    Hash chain_{};
    std::optional<Key> key_;
    std::uint64_t used_ = 0;
    int step_ = 0;
    bool failed_ = false;
};

} // namespace net
