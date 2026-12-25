#pragma once

#include "game/world_time.h"
#include "record/cbor.h"
#include "record/fields.h"
#include "record/value.h"
#include "store/store.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>

namespace hostcheck {

// Changes a closed world as if it had been closed this much earlier. Returns
// the tick at which it was closed, or nothing if it has no time.
inline std::optional<std::uint64_t> make_world_older(const std::filesystem::path& keep,
                                                     std::int64_t seconds) {
    const auto store = store::Store::open(keep / "world");
    const std::optional<std::string> bytes = store ? (*store)->get("world/time") : std::nullopt;
    const std::optional<record::Value> value = bytes ? record::read_cbor(*bytes) : std::nullopt;
    game::SavedTime time;
    if (!value || !record::read_value(*value, time)) {
        return std::nullopt;
    }
    time.saved_at -= seconds;
    store::Batch batch;
    batch.put("world/time", record::write_cbor(record::make_value(time)));
    (*store)->write(std::move(batch));
    return time.tick;
}

} // namespace hostcheck
