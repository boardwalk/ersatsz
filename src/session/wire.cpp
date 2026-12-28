#include "session/wire.h"

#include "record/cbor.h"
#include "record/value.h"
#include "record/variant.h"
#include "session/encoding.h"

#include <cstddef>
#include <utility>
#include <variant>

namespace session {

record::Value encode(const CharacterLook& look) {
    record::List list;
    list.items.push_back(record::make_value(look.character));
    list.items.push_back(game::encode(look.look));
    return record::Value(std::move(list));
}

bool decode(const record::Value& value, CharacterLook& look) {
    const auto* list = value.get_if<record::List>();
    return list != nullptr && list->items.size() == 2 &&
           record::read_value(list->items[0], look.character) &&
           game::decode(list->items[1], look.look);
}

std::string encode_message(const ClientMessage& message) {
    return record::write_cbor(record::make_variant_value(message));
}

std::optional<ClientMessage> decode_client_message(std::string_view wire) {
    const std::optional<record::Value> value = record::read_cbor(wire);
    ClientMessage message;
    return value && record::read_variant_value(*value, message) ? std::optional(std::move(message))
                                                                : std::nullopt;
}

std::string encode_message(const HostMessage& message) {
    return game::can_encode(message) ? record::write_cbor(record::make_variant_value(message))
                                     : std::string();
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
    // The most frequent messages go last, where they compress best. The inputs
    // have the names of the controls.
    TickUpdate update;
    update.inputs[{1}] = game::make_sample_input();
    all += encode_message(HostMessage(update));
    all += encode_message(
        ClientMessage(Input{.seat = {1}, .input = game::make_sample_input(), .tick = {}}));
    all += encode_message(ClientMessage(LookUpdate{}));
    all += encode_message(ClientMessage(FollowProgress{}));
    return all;
}

MessageReader::MessageReader(std::string map_path) : restorer_(std::move(map_path)) {}

std::optional<HostMessage> MessageReader::decode(std::string_view wire) {
    const std::optional<record::Value> value = record::read_cbor(wire);
    HostMessage message;
    if (!value || !record::read_variant_value(*value, message) || !restorer_.restore(message)) {
        return std::nullopt;
    }
    return message;
}

} // namespace session
