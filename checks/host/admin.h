#pragma once

#include "account/account.h"
#include "record/struct_cbor.h"
#include "store/store.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace hostcheck {

// Gives an account the flag admin before its world is hosted, as the store tool would. A
// new account gets the proof that most checks use.
inline void make_admin(store::Store& store, std::string_view name) {
    const std::string key = account::make_key(name);
    const std::optional<std::string> bytes = store.get(key);
    account::Account account;
    if (!bytes || !record::decode_cbor(*bytes, account)) {
        const account::ProofHash hash = account::hash_proof({1, 2, 3});
        account.name = name;
        account.proof_hash.bytes.assign(hash.begin(), hash.end());
    }
    if (!account.has_flag(account::kAdmin)) {
        account.flags.emplace_back(account::kAdmin);
    }
    store::Batch batch;
    batch.put(key, record::encode_cbor(account));
    store.write(std::move(batch));
}

} // namespace hostcheck
