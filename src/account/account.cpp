#include "account/account.h"

#include <monocypher.h>

#include <algorithm>
#include <cstring>
#include <random>
#include <vector>

namespace account {

namespace {

// 32 MB, in blocks of 1024 bytes.
constexpr std::uint32_t kBlocks = 32 * 1024;
constexpr std::uint32_t kPasses = 3;

const std::uint8_t* get_bytes(std::string_view text) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return reinterpret_cast<const std::uint8_t*>(text.data());
}

} // namespace

std::optional<std::string> normalize_name(std::string_view text) {
    constexpr std::size_t kShortest = 3;
    constexpr std::size_t kLongest = 24;
    if (text.size() < kShortest || text.size() > kLongest) {
        return std::nullopt;
    }
    std::string name;
    for (const char letter : text) {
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

std::optional<std::string> normalize_character_name(std::string_view text) {
    constexpr std::size_t kShortest = 2;
    constexpr std::size_t kLongest = 16;
    const auto letter = [](char each) {
        return (each >= 'a' && each <= 'z') || (each >= 'A' && each <= 'Z');
    };
    const std::size_t first = text.find_first_not_of(' ');
    if (first == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view name = text.substr(first, text.find_last_not_of(' ') - first + 1);
    if (name.size() < kShortest || name.size() > kLongest) {
        return std::nullopt;
    }
    for (std::size_t index = 0; index < name.size(); ++index) {
        const bool between = name[index] == ' ' || name[index] == '-' || name[index] == '\'';
        const bool lettered = index > 0 && index + 1 < name.size() && letter(name[index - 1]) &&
                              letter(name[index + 1]);
        if (!letter(name[index]) && !(between && lettered)) {
            return std::nullopt;
        }
    }
    return std::string(name);
}

bool is_same_name(std::string_view one, std::string_view other) {
    const auto small = [](char each) {
        return each >= 'A' && each <= 'Z' ? static_cast<char>(each - 'A' + 'a') : each;
    };
    return std::ranges::equal(one, other, {}, small, small);
}

Proof make_proof(const Realm& realm, std::string_view name, std::string_view password) {
    // Different for every account on every host.
    std::vector<std::uint8_t> salt(realm.begin(), realm.end());
    salt.insert(salt.end(), name.begin(), name.end());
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
                      .pass = get_bytes(password),
                      .salt = salt.data(),
                      .pass_size = static_cast<std::uint32_t>(password.size()),
                      .salt_size = static_cast<std::uint32_t>(salt.size()),
                  },
                  crypto_argon2_no_extras);
    crypto_wipe(work.data(), work.size() * sizeof(std::uint64_t));
    return proof;
}

Realm make_client_realm(const Realm& realm, const HostKey& host) {
    constexpr std::string_view kWhat = "ersatsz realm";
    Realm client_realm{};
    crypto_blake2b_ctx hash;
    crypto_blake2b_init(&hash, client_realm.size());
    crypto_blake2b_update(&hash, get_bytes(kWhat), kWhat.size());
    crypto_blake2b_update(&hash, realm.data(), realm.size());
    crypto_blake2b_update(&hash, host.data(), host.size());
    crypto_blake2b_final(&hash, client_realm.data());
    return client_realm;
}

ProofHash hash_proof(const Proof& proof) {
    constexpr std::string_view kWhat = "ersatsz account";
    ProofHash proof_hash{};
    crypto_blake2b_ctx hash;
    crypto_blake2b_init(&hash, proof_hash.size());
    crypto_blake2b_update(&hash, get_bytes(kWhat), kWhat.size());
    crypto_blake2b_update(&hash, proof.data(), proof.size());
    crypto_blake2b_final(&hash, proof_hash.data());
    return proof_hash;
}

bool is_correct_proof(const Proof& proof, const ProofHash& expected) {
    const ProofHash actual = hash_proof(proof);
    return crypto_verify32(actual.data(), expected.data()) == 0;
}

Realm make_realm() {
    std::random_device device;
    Realm realm{};
    for (std::size_t index = 0; index < realm.size(); index += 4) {
        const std::uint32_t random = device();
        for (std::size_t part = 0; part < 4; ++part) {
            realm.at(index + part) = static_cast<std::uint8_t>((random >> (8U * part)) & 0xFFU);
        }
    }
    return realm;
}

bool Account::has_flag(std::string_view flag) const {
    return std::ranges::find(flags, flag) != flags.end() ||
           std::ranges::find(flags, kAdmin) != flags.end();
}

std::string make_key(std::string_view name) {
    return std::string(kAccountPrefix) + std::string(name);
}

record::Bytes convert_to_bytes(const Realm& realm) {
    return {.bytes = std::string(realm.begin(), realm.end())};
}

record::Bytes convert_to_bytes(const Proof& proof) {
    return {.bytes = std::string(proof.begin(), proof.end())};
}

std::optional<Realm> read_realm(const record::Bytes& bytes) {
    Realm realm{};
    if (bytes.bytes.size() != realm.size()) {
        return std::nullopt;
    }
    std::memcpy(realm.data(), bytes.bytes.data(), realm.size());
    return realm;
}

std::optional<Proof> read_proof(const record::Bytes& bytes) {
    Proof proof{};
    if (bytes.bytes.size() != proof.size()) {
        return std::nullopt;
    }
    std::memcpy(proof.data(), bytes.bytes.data(), proof.size());
    return proof;
}

} // namespace account
