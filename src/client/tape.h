#pragma once

#include "session/link.h"
#include "session/wire.h"

#include <deque>
#include <map>
#include <string>
#include <string_view>
#include <variant>

namespace client {

// What went between a stage and its host, as a recording keeps it: each
// thing the client was told, as the bytes it would cross between machines
// as (host/wire.h), in the order it came; where each of the client's ticks
// began and ended among them; and, for a client that looks ahead of its
// host, what its players asked in each tick and how each looked at the
// world, which is what it looked ahead with and how its own were seeing. Played back in that order
// into a client's end of a link, it leaves the client's simulation as it was at every tick,
// whatever host there was and however far off.
class Tape {
public:
    // Something the host told has come.
    void told(const session::Told& told);
    // A tick of the client's begins, and ends.
    void begin_tick();
    void end_tick();
    // The client looked a tick ahead, with what its players asked and how
    // each looked at the world, by seat.
    void looked_ahead(const std::map<session::Seat, game::Input>& asked,
                      const std::map<session::Seat, game::Look>& looks);

    // What has been put on it since this was last taken.
    [[nodiscard]] std::string take();

private:
    std::string bytes_;
};

// The things on a tape.
struct TapeTold {
    session::Told told;
};
struct TapeBegin {};
struct TapeEnd {};
struct TapeAhead {
    std::map<session::Seat, game::Input> asked;
    std::map<session::Seat, game::Look> looks;
};
using TapeItem = std::variant<TapeTold, TapeBegin, TapeEnd, TapeAhead>;

// Reads what was taken from a tape, adding each thing on it to `items` in
// order: what was told is read with `reading`, which makes the level and
// the sites again. False if it is not a tape, or something on it cannot
// be read: then it is read as far as that.
[[nodiscard]] bool read_tape(std::string_view bytes, session::Reading& reading,
                             std::deque<TapeItem>& items);

} // namespace client
