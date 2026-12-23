#include "session/wire.h"

#include "record/cbor.h"
#include "record/named.h"
#include "record/value.h"
#include "session/kept.h"

#include <cstddef>
#include <utility>
#include <variant>

namespace session {

record::Value encode(const CharacterLook& looking) {
    record::List list;
    list.items.push_back(record::value_of(looking.character));
    list.items.push_back(game::encode(looking.look));
    return record::Value(std::move(list));
}

bool decode(const record::Value& value, CharacterLook& looking) {
    const auto* list = value.as<record::List>();
    return list != nullptr && list->items.size() == 2 &&
           record::read(list->items[0], looking.character) &&
           game::decode(list->items[1], looking.look);
}

std::string wire_of(const ClientMessage& asked) {
    return record::cbor_of(record::named_of(asked));
}

std::optional<ClientMessage> asked_of(std::string_view wire) {
    const std::optional<record::Value> value = record::value_of_cbor(wire);
    ClientMessage asked;
    return value && record::read_named(*value, asked) ? std::optional(std::move(asked))
                                                      : std::nullopt;
}

std::string wire_of(const HostMessage& told) {
    return game::can_encode(told) ? record::cbor_of(record::named_of(told)) : std::string();
}

namespace {

// Adds one of each kind of thing in a list of kinds, with nothing in it,
// as bytes.
template <typename Kinds, std::size_t... Each>
void add_empty(std::string& all, std::index_sequence<Each...> /*each*/) {
    ((all += wire_of(Kinds(std::in_place_index<Each>))), ...);
}

} // namespace

std::string wire_dictionary() {
    std::string all;
    add_empty<HostMessage>(all, std::make_index_sequence<std::variant_size_v<HostMessage>>());
    add_empty<ClientMessage>(all, std::make_index_sequence<std::variant_size_v<ClientMessage>>());
    // What goes every tick comes last, where it is nearest to hand.
    all += wire_of(HostMessage(TickUpdate{}));
    all += wire_of(ClientMessage(Input{}));
    all += wire_of(ClientMessage(LookUpdate{}));
    all += wire_of(ClientMessage(FollowProgress{}));
    return all;
}

Reading::Reading(std::string map_path) : arrival_(std::move(map_path)) {}

std::optional<HostMessage> Reading::told(std::string_view wire) {
    const std::optional<record::Value> value = record::value_of_cbor(wire);
    HostMessage told;
    if (!value || !record::read_named(*value, told) || !arrival_.restore(told)) {
        return std::nullopt;
    }
    return told;
}

} // namespace session
