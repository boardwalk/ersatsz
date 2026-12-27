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
// its time when it was closed, in seconds, or nothing if it has none.
inline std::optional<double> make_world_older(const std::filesystem::path& keep,
                                              std::int64_t seconds) {
    const auto store = store::Store::open_to_write(keep / "world");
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
    return time.seconds;
}

} // namespace hostcheck
