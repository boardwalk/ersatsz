#include "client/tape.h"

#include "net/bytes.h"
#include "record/cbor.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <utility>

namespace client {

namespace {

// The first byte of each item.
constexpr std::uint8_t kMessage = 1;
constexpr std::uint8_t kBegin = 2;
constexpr std::uint8_t kEnd = 3;
constexpr std::uint8_t kPrediction = 4;
constexpr std::uint8_t kLooks = 5;

std::optional<TapePrediction> read_prediction(net::Reader& in) {
    TapePrediction ahead;
    for (std::uint32_t left = in.read_u32(); left > 0; --left) {
        const std::optional<session::ClientMessage> read =
            session::decode_client_message(in.read_counted());
        const session::Input* input = read ? std::get_if<session::Input>(&*read) : nullptr;
        if (input == nullptr) {
            return std::nullopt;
        }
        ahead.inputs[input->seat] = input->input;
    }
    return ahead;
}

std::optional<TapeLooks> read_looks(net::Reader& in) {
    TapeLooks taken;
    for (std::uint32_t left = in.read_u32(); left > 0; --left) {
        const session::Seat seat{in.read_u32()};
        const std::optional<record::Value> value = record::read_cbor(in.read_counted());
        if (!value || !decode(*value, taken.looks[seat])) {
            return std::nullopt;
        }
    }
    return taken;
}

} // namespace

void Tape::add_message(const session::HostMessage& told) {
    // A level without a recipe cannot be serialized, so it cannot be replayed.
    const std::string wire = session::encode_message(told);
    if (!wire.empty()) {
        writer_.write_u8(kMessage);
        writer_.write_counted(wire);
    }
}

void Tape::begin_tick() {
    writer_.write_u8(kBegin);
}

void Tape::end_tick() {
    writer_.write_u8(kEnd);
}

void Tape::add_prediction(const std::map<session::Seat, game::Input>& asked) {
    writer_.write_u8(kPrediction);
    writer_.write_u32(static_cast<std::uint32_t>(asked.size()));
    for (const auto& [seat, input] : asked) {
        writer_.write_counted(session::encode_message(
            session::ClientMessage(session::Input{.seat = seat, .input = input, .tick = {}})));
    }
}

void Tape::add_looks(const std::map<session::Seat, Look>& looks) {
    writer_.write_u8(kLooks);
    writer_.write_u32(static_cast<std::uint32_t>(looks.size()));
    for (const auto& [seat, look] : looks) {
        writer_.write_u32(seat.value);
        writer_.write_counted(record::write_cbor(encode(look)));
    }
}

std::string Tape::take() {
    return std::exchange(writer_, {}).take();
}

bool read_tape(std::string_view bytes, session::MessageReader& reading,
               std::deque<TapeItem>& items) {
    net::Reader in(bytes);
    while (in.count_remaining() > 0) {
        const std::uint8_t kind = in.read_u8();
        std::optional<TapeItem> item;
        if (kind == kBegin) {
            item = TapeBegin{};
        } else if (kind == kEnd) {
            item = TapeEnd{};
        } else if (kind == kMessage) {
            if (auto told = reading.decode(in.read_counted())) {
                item = TapeMessage{.message = std::move(*told)};
            }
        } else if (kind == kPrediction) {
            item = read_prediction(in);
        } else if (kind == kLooks) {
            item = read_looks(in);
        }
        if (!item || !in.is_valid()) {
            return false;
        }
        items.push_back(std::move(*item));
    }
    return true;
}

} // namespace client
