#include "client/tape.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <utility>

namespace client {

namespace {

// What each thing on a tape begins with.
constexpr char kTold = 1;
constexpr char kBegin = 2;
constexpr char kEnd = 3;
constexpr char kAhead = 4;

void put_count(std::string& bytes, std::size_t count) {
    const auto written = static_cast<std::uint32_t>(count);
    std::array<char, sizeof(written)> raw{};
    std::memcpy(raw.data(), &written, sizeof(written));
    bytes.append(raw.data(), raw.size());
}

// Some bytes with how many they are before them.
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

// What the players asked in a tick that was looked ahead to, and how each
// looked at the world.
std::optional<TapeAhead> take_ahead(std::string_view& bytes) {
    TapeAhead ahead;
    const std::optional<std::uint32_t> asked = take_count(bytes);
    for (std::uint32_t i = 0; asked && i < *asked; ++i) {
        const std::optional<std::string_view> wire = take_bytes(bytes);
        const std::optional<session::Asked> read = wire ? session::asked_of(*wire) : std::nullopt;
        const session::Input* input = read ? std::get_if<session::Input>(&*read) : nullptr;
        if (input == nullptr) {
            return std::nullopt;
        }
        ahead.asked[input->seat] = input->input;
    }
    const std::optional<std::uint32_t> looks = asked ? take_count(bytes) : std::nullopt;
    for (std::uint32_t i = 0; looks && i < *looks; ++i) {
        const std::optional<std::string_view> wire = take_bytes(bytes);
        const std::optional<session::Asked> read = wire ? session::asked_of(*wire) : std::nullopt;
        const session::Looked* looked = read ? std::get_if<session::Looked>(&*read) : nullptr;
        if (looked == nullptr) {
            return std::nullopt;
        }
        ahead.looks[looked->seat] = looked->look;
    }
    return looks ? std::optional(std::move(ahead)) : std::nullopt;
}

} // namespace

void Tape::told(const session::Told& told) {
    // A level with no recipe has no bytes, and is not on the tape: there
    // is no playing it back.
    const std::string wire = session::wire_of(told);
    if (!wire.empty()) {
        bytes_.push_back(kTold);
        put_bytes(bytes_, wire);
    }
}

void Tape::begin_tick() {
    bytes_.push_back(kBegin);
}

void Tape::end_tick() {
    bytes_.push_back(kEnd);
}

void Tape::looked_ahead(const std::map<session::Seat, game::Input>& asked,
                        const std::map<session::Seat, game::Look>& looks) {
    bytes_.push_back(kAhead);
    put_count(bytes_, asked.size());
    for (const auto& [seat, input] : asked) {
        put_bytes(bytes_, session::wire_of(session::Asked(
                              session::Input{.seat = seat, .input = input, .tick = 0})));
    }
    put_count(bytes_, looks.size());
    for (const auto& [seat, look] : looks) {
        put_bytes(bytes_,
                  session::wire_of(session::Asked(session::Looked{.seat = seat, .look = look})));
    }
}

std::string Tape::take() {
    return std::exchange(bytes_, {});
}

bool read_tape(std::string_view bytes, session::Reading& reading, std::deque<TapeItem>& items) {
    while (!bytes.empty()) {
        const char kind = bytes.front();
        bytes.remove_prefix(1);
        if (kind == kBegin) {
            items.emplace_back(TapeBegin{});
        } else if (kind == kEnd) {
            items.emplace_back(TapeEnd{});
        } else if (kind == kTold) {
            const std::optional<std::string_view> wire = take_bytes(bytes);
            std::optional<session::Told> told = wire ? reading.told(*wire) : std::nullopt;
            if (!told) {
                return false;
            }
            items.emplace_back(TapeTold{.told = std::move(*told)});
        } else if (kind == kAhead) {
            std::optional<TapeAhead> ahead = take_ahead(bytes);
            if (!ahead) {
                return false;
            }
            items.emplace_back(std::move(*ahead));
        } else {
            return false;
        }
    }
    return true;
}

} // namespace client
