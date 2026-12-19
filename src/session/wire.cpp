#include "session/wire.h"

#include "record/cbor.h"
#include "record/named.h"
#include "record/value.h"
#include "session/kept.h"

#include <utility>

namespace session {

record::Value kept(const Looking& looking) {
    record::List list;
    list.items.push_back(record::value_of(looking.character));
    list.items.push_back(game::kept(looking.look));
    return record::Value(std::move(list));
}

bool kept_as(const record::Value& value, Looking& looking) {
    const auto* list = value.as<record::List>();
    return list != nullptr && list->items.size() == 2 &&
           record::read(list->items[0], looking.character) &&
           game::kept_as(list->items[1], looking.look);
}

std::string wire_of(const Asked& asked) {
    return record::cbor_of(record::named_of(asked));
}

std::optional<Asked> asked_of(std::string_view wire) {
    const std::optional<record::Value> value = record::value_of_cbor(wire);
    Asked asked;
    return value && record::read_named(*value, asked) ? std::optional(std::move(asked))
                                                      : std::nullopt;
}

std::string wire_of(const Told& told) {
    return game::goes_as_bytes(told) ? record::cbor_of(record::named_of(told)) : std::string();
}

Reading::Reading(std::string map_path) : arrival_(std::move(map_path)) {}

std::optional<Told> Reading::told(std::string_view wire) {
    const std::optional<record::Value> value = record::value_of_cbor(wire);
    Told told;
    if (!value || !record::read_named(*value, told) || !arrival_.arrived(told)) {
        return std::nullopt;
    }
    return told;
}

} // namespace session
