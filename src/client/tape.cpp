#include "client/tape.h"

#include "record/cbor.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <utility>

namespace client {

namespace {

// The first byte of each item.
constexpr char kMessage = 1;
constexpr char kBegin = 2;
constexpr char kEnd = 3;
constexpr char kPrediction = 4;
constexpr char kLooks = 5;

void put_count(std::string& bytes, std::size_t count) {
    const auto written = static_cast<std::uint32_t>(count);
    std::array<char, sizeof(written)> raw{};
    std::memcpy(raw.data(), &written, sizeof(written));
    bytes.append(raw.data(), raw.size());
}

// Prefixes the bytes with their count.
void put_bytes(std::string& bytes, std::string_view some) {
    put_count(bytes, some.size());
    bytes.append(some);
}

std::optional<std::uint32_t> take_count(std::string_view& bytes) {
    std::uint32_t count = 0;
    if (bytes.size() < sizeof(count)) {
        return std::nullopt;
    }
    std::memcpy(&count, bytes.data(), sizeof(count));
    bytes.remove_prefix(sizeof(count));
    return count;
}

std::optional<std::string_view> take_bytes(std::string_view& bytes) {
    const std::optional<std::uint32_t> count = take_count(bytes);
    if (!count || bytes.size() < *count) {
        return std::nullopt;
    }
    const std::string_view some = bytes.substr(0, *count);
    bytes.remove_prefix(*count);
    return some;
}

std::optional<TapePrediction> take_prediction(std::string_view& bytes) {
    TapePrediction ahead;
    const std::optional<std::uint32_t> asked = take_count(bytes);
    for (std::uint32_t i = 0; asked && i < *asked; ++i) {
        const std::optional<std::string_view> wire = take_bytes(bytes);
        const std::optional<session::ClientMessage> read =
            wire ? session::decode_client_message(*wire) : std::nullopt;
        const session::Input* input = read ? std::get_if<session::Input>(&*read) : nullptr;
        if (input == nullptr) {
            return std::nullopt;
        }
        ahead.inputs[input->seat] = input->input;
    }
    return asked ? std::optional(std::move(ahead)) : std::nullopt;
}

std::optional<TapeLooks> take_looks(std::string_view& bytes) {
    TapeLooks taken;
    const std::optional<std::uint32_t> count = take_count(bytes);
    for (std::uint32_t i = 0; count && i < *count; ++i) {
        const std::optional<std::uint32_t> seat = take_count(bytes);
        const std::optional<std::string_view> wire = seat ? take_bytes(bytes) : std::nullopt;
        const std::optional<record::Value> value = wire ? record::read_cbor(*wire) : std::nullopt;
        Look look;
        if (!value || !decode(*value, look)) {
            return std::nullopt;
        }
        taken.looks[session::Seat{*seat}] = look;
    }
    return count ? std::optional(std::move(taken)) : std::nullopt;
}

} // namespace

void Tape::add_message(const session::HostMessage& told) {
    // A level without a recipe cannot be serialized, so it cannot be replayed.
    const std::string wire = session::encode_message(told);
    if (!wire.empty()) {
        bytes_.push_back(kMessage);
        put_bytes(bytes_, wire);
    }
}

void Tape::begin_tick() {
    bytes_.push_back(kBegin);
}

void Tape::end_tick() {
    bytes_.push_back(kEnd);
}

void Tape::add_prediction(const std::map<session::Seat, game::Input>& asked) {
    bytes_.push_back(kPrediction);
    put_count(bytes_, asked.size());
    for (const auto& [seat, input] : asked) {
        put_bytes(bytes_, session::encode_message(session::ClientMessage(
                              session::Input{.seat = seat, .input = input, .tick = {}})));
    }
}

void Tape::add_looks(const std::map<session::Seat, Look>& looks) {
    bytes_.push_back(kLooks);
    put_count(bytes_, looks.size());
    for (const auto& [seat, look] : looks) {
        put_count(bytes_, seat.value);
        put_bytes(bytes_, record::write_cbor(encode(look)));
    }
}

std::string Tape::take() {
    return std::exchange(bytes_, {});
}

bool read_tape(std::string_view bytes, session::MessageReader& reading,
               std::deque<TapeItem>& items) {
    while (!bytes.empty()) {
        const char kind = bytes.front();
        bytes.remove_prefix(1);
        if (kind == kBegin) {
            items.emplace_back(TapeBegin{});
        } else if (kind == kEnd) {
            items.emplace_back(TapeEnd{});
        } else if (kind == kMessage) {
            const std::optional<std::string_view> wire = take_bytes(bytes);
            std::optional<session::HostMessage> told = wire ? reading.decode(*wire) : std::nullopt;
            if (!told) {
                return false;
            }
            items.emplace_back(TapeMessage{.message = std::move(*told)});
        } else if (kind == kPrediction) {
            std::optional<TapePrediction> ahead = take_prediction(bytes);
            if (!ahead) {
                return false;
            }
            items.emplace_back(std::move(*ahead));
        } else if (kind == kLooks) {
            std::optional<TapeLooks> looks = take_looks(bytes);
            if (!looks) {
                return false;
            }
            items.emplace_back(std::move(*looks));
        } else {
            return false;
        }
    }
    return true;
}

} // namespace client
