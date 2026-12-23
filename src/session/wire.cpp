#include "session/wire.h"

#include "record/cbor.h"
#include "record/named.h"
#include "record/value.h"
#include "session/encoding.h"

#include <cstddef>
#include <utility>
#include <variant>

namespace session {

record::Value encode(const CharacterLook& look) {
    record::List list;
    list.items.push_back(record::value_of(look.character));
    list.items.push_back(game::encode(look.look));
    return record::Value(std::move(list));
}

bool decode(const record::Value& value, CharacterLook& look) {
    const auto* list = value.as<record::List>();
    return list != nullptr && list->items.size() == 2 &&
           record::read(list->items[0], look.character) && game::decode(list->items[1], look.look);
}

std::string encode_message(const ClientMessage& message) {
    return record::cbor_of(record::named_of(message));
}

std::optional<ClientMessage> decode_client_message(std::string_view wire) {
    const std::optional<record::Value> value = record::value_of_cbor(wire);
    ClientMessage message;
    return value && record::read_named(*value, message) ? std::optional(std::move(message))
                                                        : std::nullopt;
}

std::string encode_message(const HostMessage& message) {
    return game::can_encode(message) ? record::cbor_of(record::named_of(message)) : std::string();
}

namespace {

template <typename Kinds, std::size_t... Each>
void append_empty_messages(std::string& all, std::index_sequence<Each...> /*each*/) {
    ((all += encode_message(Kinds(std::in_place_index<Each>))), ...);
}

} // namespace

std::string build_wire_dictionary() {
    std::string all;
    append_empty_messages<HostMessage>(
        all, std::make_index_sequence<std::variant_size_v<HostMessage>>());
    append_empty_messages<ClientMessage>(
        all, std::make_index_sequence<std::variant_size_v<ClientMessage>>());
    // The most frequent messages go last, where they compress best.
    all += encode_message(HostMessage(TickUpdate{}));
    all += encode_message(ClientMessage(Input{}));
    all += encode_message(ClientMessage(LookUpdate{}));
    all += encode_message(ClientMessage(FollowProgress{}));
    return all;
}

MessageReader::MessageReader(std::string map_path) : restorer_(std::move(map_path)) {}

std::optional<HostMessage> MessageReader::decode(std::string_view wire) {
    const std::optional<record::Value> value = record::value_of_cbor(wire);
    HostMessage message;
    if (!value || !record::read_named(*value, message) || !restorer_.restore(message)) {
        return std::nullopt;
    }
    return message;
}

} // namespace session
