#pragma once

#include "session/link.h"
#include "session/wire.h"

#include <deque>
#include <map>
#include <string>
#include <string_view>
#include <variant>

namespace client {

// Records messages from the host, tick boundaries and predictions in order.
// Replaying them reproduces the client's simulation at every tick.
class Tape {
public:
    void add_message(const session::HostMessage& told);
    void begin_tick();
    void end_tick();
    // Records the input and views, by seat, that the client predicted a tick
    // with.
    void add_prediction(const std::map<session::Seat, game::Input>& asked,
                        const std::map<session::Seat, game::Look>& looks);

    // Returns the bytes added since the last call.
    [[nodiscard]] std::string take();

private:
    std::string bytes_;
};

struct TapeMessage {
    session::HostMessage message;
};
struct TapeBegin {};
struct TapeEnd {};
struct TapePrediction {
    std::map<session::Seat, game::Input> inputs;
    std::map<session::Seat, game::Look> looks;
};
using TapeItem = std::variant<TapeMessage, TapeBegin, TapeEnd, TapePrediction>;

// Appends to `items`. Returns false at the first item it cannot read, keeping
// those before it.
[[nodiscard]] bool read_tape(std::string_view bytes, session::MessageReader& reading,
                             std::deque<TapeItem>& items);

} // namespace client
