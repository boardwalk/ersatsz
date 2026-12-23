#include "client/logins.h"

#include "files/files.h"
#include "logging/logging.h"
#include "net/noise.h"

#include <algorithm>
#include <array>
#include <map>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>

namespace client {

namespace {

const logging::Tag kLog("client.logins");

std::filesystem::path get_logins_path(const std::filesystem::path& user_folder) {
    return user_folder / "logins.txt";
}

std::string format_realm(const account::Realm& realm) {
    constexpr std::array<char, 17> kDigits{"0123456789abcdef"};
    std::string text;
    for (const std::uint8_t byte : realm) {
        text.push_back(kDigits.at(byte >> 4U));
        text.push_back(kDigits.at(byte & 0xFU));
    }
    return text;
}

// Keyed by formatted realm and account name.
using Logins = std::map<std::pair<std::string, std::string>, account::Proof>;

Logins read_logins(const std::filesystem::path& user_folder) {
    Logins kept;
    std::istringstream in(files::read(get_logins_path(user_folder)).value_or(""));
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream words(line);
        std::string realm;
        std::string name;
        std::string proof;
        std::string more;
        // Skip lines written by older builds.
        if (!(words >> realm >> name >> proof) || (words >> more) ||
            realm.size() != 2 * account::Realm().size()) {
            continue;
        }
        if (const std::optional<account::Proof> read = net::key_of(proof)) {
            kept[{realm, name}] = *read;
        } else {
            kept.erase({realm, name});
        }
    }
    return kept;
}

// Rewrites the whole file, so that removed logins do not linger in it.
void write_logins(const std::filesystem::path& user_folder, const Logins& kept) {
    std::string text;
    for (const auto& [key, proof] : kept) {
        text += key.first + ' ' + key.second + ' ' + net::written(proof) + '\n';
    }
    if (!files::write(get_logins_path(user_folder), text, files::Readers::Owner)) {
        logging::warn(kLog, "could not save the logins");
    }
}

} // namespace

std::vector<SavedLogin> load_logins(const std::optional<std::filesystem::path>& user_folder,
                                    const account::Realm& realm) {
    std::vector<SavedLogin> saved;
    if (!user_folder) {
        return saved;
    }
    const std::string where = format_realm(realm);
    for (const auto& [key, proof] : read_logins(*user_folder)) {
        if (key.first == where) {
            saved.push_back({.name = key.second, .proof = proof});
        }
    }
    return saved;
}

void save_login(const std::optional<std::filesystem::path>& user_folder,
                const account::Realm& realm, const std::string& name, const account::Proof& proof) {
    if (!user_folder) {
        return;
    }
    Logins kept = read_logins(*user_folder);
    kept[{format_realm(realm), name}] = proof;
    write_logins(*user_folder, kept);
}

void remove_login(const std::optional<std::filesystem::path>& user_folder,
                  const account::Realm& realm, const std::string& name) {
    if (!user_folder) {
        return;
    }
    Logins kept = read_logins(*user_folder);
    if (kept.erase({format_realm(realm), name}) > 0) {
        write_logins(*user_folder, kept);
    }
}

} // namespace client
