#include "account/password.h"

#include <monocypher.h>
#include <zxcvbn.h>

#include <array>
#include <string>

namespace account {

bool is_strong_password(std::string_view password, std::string_view name) {
    constexpr double kLeastBits = 23.25; // ten million guesses
    if (password.size() > kMaxPasswordSize || password.contains('\0')) {
        return false;
    }
    const std::string text(password);
    const std::string own_name(name);
    std::array<const char*, 3> easy_words = {own_name.c_str(), "ersatsz", nullptr};
    return ZxcvbnMatch(text.c_str(), easy_words.data(), nullptr) >= kLeastBits;
}

std::optional<ProofHash> hash_new_password(const Realm& realm, const HostKey& secret,
                                           std::string_view name, std::string_view password) {
    if (!is_strong_password(password, name)) {
        return std::nullopt;
    }
    HostKey host{};
    crypto_x25519_public_key(host.data(), secret.data());
    return hash_proof(make_proof(make_client_realm(realm, host), name, password));
}

} // namespace account
