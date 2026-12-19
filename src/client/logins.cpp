#include "client/logins.h"

#include "net/noise.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>

namespace client {

namespace {

std::filesystem::path logins_file(const std::filesystem::path& own) {
    return own / "logins.txt";
}

// A realm as it is written: two letters to a byte.
std::string written(const account::Realm& realm) {
    constexpr std::array<char, 17> kDigits{"0123456789abcdef"};
    std::string text;
    for (const std::uint8_t byte : realm) {
        text.push_back(kDigits.at(byte >> 4U));
        text.push_back(kDigits.at(byte & 0xFU));
    }
    return text;
}

// Every login that is kept, by realm as written and then by name: a later
// line is instead of an earlier one for the same, and one with no proof
// forgets it.
using Kept = std::map<std::pair<std::string, std::string>, account::Proof>;

Kept read(const std::filesystem::path& own) {
    Kept kept;
    std::ifstream in(logins_file(own));
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream words(line);
        std::string realm;
        std::string name;
        std::string proof;
        std::string more;
        // A line of some other kind, as an older build wrote them, is let
        // go, and the lines after it are read as they are.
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

// Writes them all again, so that what was forgotten is gone from the file
// too, and has nobody else on the machine read it.
void write(const std::filesystem::path& own, const Kept& kept) {
    std::error_code error;
    std::filesystem::create_directories(own, error);
    const std::filesystem::path file = logins_file(own);
    {
        // Made empty and closed to others before anything is in it.
        const std::ofstream made(file, std::ios::trunc);
    }
    std::filesystem::permissions(
        file, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write, error);
    std::ofstream out(file, std::ios::app);
    for (const auto& [whose, proof] : kept) {
        out << whose.first << ' ' << whose.second << ' ' << net::written(proof) << '\n';
    }
}

} // namespace

std::vector<SavedLogin> saved_logins(const std::optional<std::filesystem::path>& own,
                                     const account::Realm& realm) {
    std::vector<SavedLogin> saved;
    if (!own) {
        return saved;
    }
    const std::string where = written(realm);
    for (const auto& [whose, proof] : read(*own)) {
        if (whose.first == where) {
            saved.push_back({.name = whose.second, .proof = proof});
        }
    }
    return saved;
}

void remember_login(const std::optional<std::filesystem::path>& own, const account::Realm& realm,
                    const std::string& name, const account::Proof& proof) {
    if (!own) {
        return;
    }
    Kept kept = read(*own);
    kept[{written(realm), name}] = proof;
    write(*own, kept);
}

void forget_login(const std::optional<std::filesystem::path>& own, const account::Realm& realm,
                  const std::string& name) {
    if (!own) {
        return;
    }
    Kept kept = read(*own);
    if (kept.erase({written(realm), name}) > 0) {
        write(*own, kept);
    }
}

} // namespace client
