#pragma once

#include "record/fields.h"
#include "sim/ids.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Accounts on a host, which saves only a hash of the proof that players log in with.
// docs/accounts.md explains this.
namespace account {

// A random number that each host makes with its world.
using Realm = std::array<std::uint8_t, 16>;
using HostKey = std::array<std::uint8_t, 32>;
using Proof = std::array<std::uint8_t, 32>;
using ProofHash = std::array<std::uint8_t, 32>;

// Converts to lower case. Returns nothing unless it has 3 to 24 letters,
// digits, hyphens and underscores.
[[nodiscard]] std::optional<std::string> normalize_name(std::string_view text);

// Removes outer spaces. Returns nothing unless it has 2 to 16 letters, with
// single spaces, hyphens or apostrophes between them.
[[nodiscard]] std::optional<std::string> normalize_character_name(std::string_view text);
// Ignores case.
[[nodiscard]] bool is_same_name(std::string_view one, std::string_view other);

// Includes the host's key, so that a fake host cannot use the proofs it gets.
[[nodiscard]] Realm make_client_realm(const Realm& realm, const HostKey& host);

// Slow on purpose: about 0.1 seconds and 32 MB. `realm` is from make_client_realm().
[[nodiscard]] Proof make_proof(const Realm& realm, std::string_view name,
                               std::string_view password);

[[nodiscard]] ProofHash hash_proof(const Proof& proof);
[[nodiscard]] bool is_correct_proof(const Proof& proof, const ProofHash& expected);

[[nodiscard]] Realm make_realm();
[[nodiscard]] HostKey make_host_secret();

// Saved in the store.
struct Account {
    std::string name;
    ProofHash proof_hash{};
    std::vector<sim::CharacterId> characters;
    std::vector<std::string> flags;

    [[nodiscard]] bool has_flag(std::string_view flag) const;
};

template <typename Fields> void describe(Fields& fields, Account& account) {
    fields("name", account.name);
    fields("proof_hash", account.proof_hash);
    fields("characters", account.characters);
    fields("flags", account.flags);
}

constexpr std::string_view kAccountPrefix = "account/";
constexpr std::string_view kRealmKey = "world/realm";
constexpr std::string_view kHostKeyKey = "world/host_key";
[[nodiscard]] std::string make_key(std::string_view name);

constexpr std::string_view kAdmin = "admin";
// Only to create accounts and set passwords.
constexpr std::string_view kAccounts = "accounts";

// Adds or removes a flag. Returns false for one to add that means nothing.
[[nodiscard]] bool set_flag(Account& account, std::string_view flag, bool on);

} // namespace account
