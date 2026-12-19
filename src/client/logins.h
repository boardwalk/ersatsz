#pragma once

#include "account/account.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// The accounts whose players have asked to be remembered on this machine:
// kept in the player's own folder, in logins.txt, a line for each of a
// host's realm, the account's name and the proof that goes with its
// password there (account/account.h). The password itself is never kept.
// Whoever can read the file can be those players on those hosts, so it is
// its owner's alone to read, and nothing is put in it unasked.
namespace client {

struct SavedLogin {
    std::string name;
    account::Proof proof{};
};

// Those remembered for the host with this realm, by name, in the order of
// their names. None with no folder.
[[nodiscard]] std::vector<SavedLogin> saved_logins(const std::optional<std::filesystem::path>& own,
                                                   const account::Realm& realm);

// Remembers one, in place of any there was for that host and name; and
// forgets one.
void remember_login(const std::optional<std::filesystem::path>& own, const account::Realm& realm,
                    const std::string& name, const account::Proof& proof);
void forget_login(const std::optional<std::filesystem::path>& own, const account::Realm& realm,
                  const std::string& name);

} // namespace client
