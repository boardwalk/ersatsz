#pragma once

#include "record/fields.h"
#include "record/value.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Accounts: who a player is to a host that keeps a world. An account is a
// name and a password, made the first time someone says a name the host
// has not heard, and from then on theirs wherever they play from. Every
// player has one, and plays the characters that are its own.
//
// The password never leaves the player's machine. What the client sends is
// a proof: the password worked on slowly, with the name and with a number
// that is the host's own, its realm, so that the same password is another
// proof for another name or another host. The realm a client works with is
// not the one the host says alone, but that and the key the host showed
// as the client reached it (realm_at), which no other host can show: so a
// host that says another's realm is given proofs that are no use to the
// other. The host keeps not the proof but a hash of it. So whoever reads what a host keeps cannot
// say the proof, and whoever hears a proof has still to work through every password they can think
// of, slowly, to learn the password; and the host itself does nothing slow when someone logs in.
// The arithmetic is Monocypher's: Argon2id for the slow working, BLAKE2b for the hash.
namespace account {

// A host's own number, made once when its world is.
using Realm = std::array<std::uint8_t, 16>;
// The key a host shows to whoever reaches it, and no other host can.
using HostKey = std::array<std::uint8_t, 32>;
// What a client sends to show it knows the password; and what a host
// keeps to know a proof by.
using Proof = std::array<std::uint8_t, 32>;
using Kept = std::array<std::uint8_t, 32>;

// A name as it is kept, from one as written: small letters. Nothing if it
// is no name: three to twenty-four letters, digits, hyphens and
// underlines.
[[nodiscard]] std::optional<std::string> name_of(std::string_view written);

// A character's name as it is kept, from one as written, with the spaces
// round it gone: capitals stay as they are. Nothing if it is no name: two
// to sixteen letters, with a space, a hyphen or an apostrophe between two
// of them here and there. And whether two names are the same to a host,
// which they are if only their capitals differ: no two characters on a host
// have the same.
[[nodiscard]] std::optional<std::string> character_name_of(std::string_view written);
[[nodiscard]] bool same_name(std::string_view one, std::string_view other);

// A host's realm as it is to a client that reached a host showing this
// key: what the client's proofs are made with, and what it keeps of them
// is kept under.
[[nodiscard]] Realm realm_at(const Realm& realm, const HostKey& host);

// The proof that goes with a password, for a name as it is kept, on a host
// with this realm, as it is to the client (realm_at). Takes a tenth of a second or so, and
// thirty-two megabytes while it does.
[[nodiscard]] Proof proof_of(const Realm& realm, std::string_view name, std::string_view password);

// What a host keeps of a proof, and whether a proof is the one kept.
[[nodiscard]] Kept kept_of(const Proof& proof);
[[nodiscard]] bool proves(const Proof& proof, const Kept& kept);

// A realm made by chance.
[[nodiscard]] Realm new_realm();

// What a host keeps of an account, under account/NAME: what its proof is
// known by; the characters that are its own, by the numbers they are kept
// under; and what it is let do that others are not, each a word. "admin"
// is let do everything.
struct Account {
    std::string name;
    record::Bytes proof_hash;
    std::vector<std::uint64_t> characters;
    std::vector<std::string> flags;

    [[nodiscard]] bool has(std::string_view flag) const;
};

template <typename Fields> void describe(Fields& fields, Account& account) {
    fields("name", account.name);
    fields("proof_hash", account.proof_hash);
    fields("characters", account.characters);
    fields("flags", account.flags);
}

// What accounts are kept under, the key of one, and the key the realm is
// kept under.
constexpr std::string_view kAccounts = "account/";
constexpr std::string_view kRealmKey = "world/realm";
[[nodiscard]] std::string key_of(std::string_view name);

// The flag that lets an account do everything.
constexpr std::string_view kAdmin = "admin";

// A realm, a proof and what is kept of one as bytes for a record, and back:
// nothing if they are not the right length.
[[nodiscard]] record::Bytes bytes_of(const Realm& realm);
[[nodiscard]] record::Bytes bytes_of(const Proof& proof);
[[nodiscard]] std::optional<Realm> realm_of(const record::Bytes& bytes);
[[nodiscard]] std::optional<Proof> proof_from(const record::Bytes& bytes);

} // namespace account
