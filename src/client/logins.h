#pragma once

#include "account/account.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// Accounts remembered on this machine, in logins.txt in the player's folder: a
// host's realm, the account name and a password proof on each line.
namespace client {

struct SavedLogin {
    std::string name;
    account::Proof proof{};
};

// Sorted by name. Empty if there is no folder.
[[nodiscard]] std::vector<SavedLogin>
load_logins(const std::optional<std::filesystem::path>& user_folder, const account::Realm& realm);

// Replaces any login saved for that host and name.
void save_login(const std::optional<std::filesystem::path>& user_folder,
                const account::Realm& realm, const std::string& name, const account::Proof& proof);
void remove_login(const std::optional<std::filesystem::path>& user_folder,
                  const account::Realm& realm, const std::string& name);

} // namespace client
