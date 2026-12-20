#include "account/account.h"

#include <monocypher.h>

#include <algorithm>
#include <cstring>
#include <random>
#include <vector>

namespace account {

namespace {

// How slow the working of a password is: thirty-two megabytes, three times
// over.
constexpr std::uint32_t kBlocks = 32 * 1024;
constexpr std::uint32_t kPasses = 3;

const std::uint8_t* bytes(std::string_view text) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return reinterpret_cast<const std::uint8_t*>(text.data());
}

} // namespace

std::optional<std::string> name_of(std::string_view written) {
    constexpr std::size_t kShortest = 3;
    constexpr std::size_t kLongest = 24;
    if (written.size() < kShortest || written.size() > kLongest) {
        return std::nullopt;
    }
    std::string name;
    for (const char letter : written) {
        const bool small = letter >= 'a' && letter <= 'z';
        const bool capital = letter >= 'A' && letter <= 'Z';
        const bool other = (letter >= '0' && letter <= '9') || letter == '-' || letter == '_';
        if (!small && !capital && !other) {
            return std::nullopt;
        }
        name.push_back(capital ? static_cast<char>(letter - 'A' + 'a') : letter);
    }
    return name;
}

std::optional<std::string> character_name_of(std::string_view written) {
    constexpr std::size_t kShortest = 2;
    constexpr std::size_t kLongest = 16;
    const auto letter = [](char each) {
        return (each >= 'a' && each <= 'z') || (each >= 'A' && each <= 'Z');
    };
    const std::size_t first = written.find_first_not_of(' ');
    if (first == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view name = written.substr(first, written.find_last_not_of(' ') - first + 1);
    if (name.size() < kShortest || name.size() > kLongest) {
        return std::nullopt;
    }
    for (std::size_t at = 0; at < name.size(); ++at) {
        const bool between = name[at] == ' ' || name[at] == '-' || name[at] == '\'';
        // What is between letters has a letter on each side of it.
        const bool lettered =
            at > 0 && at + 1 < name.size() && letter(name[at - 1]) && letter(name[at + 1]);
        if (!letter(name[at]) && !(between && lettered)) {
            return std::nullopt;
        }
    }
    return std::string(name);
}

bool same_name(std::string_view one, std::string_view other) {
    const auto small = [](char each) {
        return each >= 'A' && each <= 'Z' ? static_cast<char>(each - 'A' + 'a') : each;
    };
    return std::ranges::equal(one, other, {}, small, small);
}

Proof proof_of(const Realm& realm, std::string_view name, std::string_view password) {
    // The salt is the realm and the name: another for every account of
    // every host.
    std::vector<std::uint8_t> salt(realm.begin(), realm.end());
    salt.insert(salt.end(), name.begin(), name.end());
    // A megabyte is 1024 blocks of 1024 bytes.
    std::vector<std::uint64_t> work(static_cast<std::size_t>(kBlocks) * 128);
    Proof proof{};
    crypto_argon2(proof.data(), static_cast<std::uint32_t>(proof.size()), work.data(),
                  {
                      .algorithm = CRYPTO_ARGON2_ID,
                      .nb_blocks = kBlocks,
                      .nb_passes = kPasses,
                      .nb_lanes = 1,
                  },
                  {
                      .pass = bytes(password),
                      .salt = salt.data(),
                      .pass_size = static_cast<std::uint32_t>(password.size()),
                      .salt_size = static_cast<std::uint32_t>(salt.size()),
                  },
                  crypto_argon2_no_extras);
    crypto_wipe(work.data(), work.size() * sizeof(std::uint64_t));
    return proof;
}

Realm realm_at(const Realm& realm, const HostKey& host) {
    constexpr std::string_view kWhat = "ersatsz realm";
    Realm at{};
    crypto_blake2b_ctx hash;
    crypto_blake2b_init(&hash, at.size());
    crypto_blake2b_update(&hash, bytes(kWhat), kWhat.size());
    crypto_blake2b_update(&hash, realm.data(), realm.size());
    crypto_blake2b_update(&hash, host.data(), host.size());
    crypto_blake2b_final(&hash, at.data());
    return at;
}

Kept kept_of(const Proof& proof) {
    constexpr std::string_view kWhat = "ersatsz account";
    Kept kept{};
    crypto_blake2b_ctx hash;
    crypto_blake2b_init(&hash, kept.size());
    crypto_blake2b_update(&hash, bytes(kWhat), kWhat.size());
    crypto_blake2b_update(&hash, proof.data(), proof.size());
    crypto_blake2b_final(&hash, kept.data());
    return kept;
}

bool proves(const Proof& proof, const Kept& kept) {
    const Kept made = kept_of(proof);
    return crypto_verify32(made.data(), kept.data()) == 0;
}

Realm new_realm() {
    std::random_device machine;
    Realm realm{};
    for (std::size_t at = 0; at < realm.size(); at += 4) {
        const std::uint32_t some = machine();
        for (std::size_t part = 0; part < 4; ++part) {
            realm.at(at + part) = static_cast<std::uint8_t>((some >> (8U * part)) & 0xFFU);
        }
    }
    return realm;
}

bool Account::has(std::string_view flag) const {
    return std::ranges::find(flags, flag) != flags.end() ||
           std::ranges::find(flags, kAdmin) != flags.end();
}

std::string key_of(std::string_view name) {
    return std::string(kAccounts) + std::string(name);
}

record::Bytes bytes_of(const Realm& realm) {
    return {.bytes = std::string(realm.begin(), realm.end())};
}

record::Bytes bytes_of(const Proof& proof) {
    return {.bytes = std::string(proof.begin(), proof.end())};
}

std::optional<Realm> realm_of(const record::Bytes& bytes) {
    Realm realm{};
    if (bytes.bytes.size() != realm.size()) {
        return std::nullopt;
    }
    std::memcpy(realm.data(), bytes.bytes.data(), realm.size());
    return realm;
}

std::optional<Proof> proof_from(const record::Bytes& bytes) {
    Proof proof{};
    if (bytes.bytes.size() != proof.size()) {
        return std::nullopt;
    }
    std::memcpy(proof.data(), bytes.bytes.data(), proof.size());
    return proof;
}

} // namespace account
