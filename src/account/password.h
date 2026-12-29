#pragma once

#include "account/account.h"

#include <cstddef>
#include <optional>
#include <string_view>

// New passwords. docs/accounts.md explains who sees them.
namespace account {

constexpr std::size_t kMaxPasswordSize = 200; // in bytes

// Estimates how many guesses someone would need who tries common passwords, names, dates
// and patterns first. False below ten million.
[[nodiscard]] bool is_strong_password(std::string_view password, std::string_view name);

// The password cannot be used: it is too long or too easy to guess.
constexpr std::string_view kWeakPassword = "that password is too easy to guess";

// Makes the hash that a world saves for a new password. Slow on purpose, as make_proof().
// Returns nothing if the password is weak. `secret` is the world's kHostKeyKey.
[[nodiscard]] std::optional<ProofHash> hash_new_password(const Realm& realm, const HostKey& secret,
                                                         std::string_view name,
                                                         std::string_view password);

} // namespace account
