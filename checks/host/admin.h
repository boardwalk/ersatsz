#pragma once

#include "account/account.h"
#include "common/maps.h"
#include "game/host.h"
#include "game/level.h"
#include "land/land.h"
#include "record/struct_cbor.h"
#include "store/store.h"
#include "world/level.h"

#include <memory>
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
        account.name = name;
        account.proof_hash = account::hash_proof({1, 2, 3});
    }
    if (!account.has_flag(account::kAdmin)) {
        account.flags.emplace_back(account::kAdmin);
    }
    store::Batch batch;
    batch.put(key, record::encode_cbor(account));
    store.write(std::move(batch));
}

constexpr int kWorldLevels = 11;

// The land of a new world, which the map must be able to make.
inline world::Level make_land_level(const std::shared_ptr<const land::MapLand>& map) {
    return land::make_map_level(map, check::kLandStart, game::kLandReach, land::kLandBlock,
                                kWorldLevels);
}

inline world::Land make_land(const std::shared_ptr<const land::MapLand>& map) {
    return make_land_level(map).land.value_or(world::Land());
}

} // namespace hostcheck
