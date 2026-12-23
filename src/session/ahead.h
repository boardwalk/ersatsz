#pragma once

#include "session/link.h"
#include "session/replica.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace session {

// How a client that looks ahead is getting on: the last tick the host has
// told it of, with every one before it, and the tick it has looked ahead
// to; how many times it found it had guessed a tick wrong and went back,
// and how many ticks it took again for that; and how many ticks did not
// come out as the host's did, which only a fault brings about.
struct AheadStats {
    std::uint64_t told = 0;
    std::uint64_t ahead = 0;
    std::uint64_t wrong = 0;
    std::uint64_t again = 0;
    std::uint64_t apart = 0;
};

// A client's own simulation of a world whose host is some way off: what the
// client asks takes a while to get there, and what the host tells a while
// to come back, and the players are not to wait for either.
//
// So the client is ahead of the host. It asks for each tick before the
// host takes it, far enough ahead for the asking to arrive in time, and
// takes the tick itself at once, guessing the rest of it: that nothing
// else is done to the simulation, and that every character not its own
// goes on being asked for what it was last known to be. Its own players
// see what they ask for happen without delay.
//
// The host is never wrong and never goes back. When it tells of a tick
// that came out as guessed, nothing is done. When one did not, because
// someone else asked for something new, or something of the client's own
// came too late, or a site was placed, the client goes back to the last
// tick the host told of and takes every tick since again, with what it
// knows now.
//
// It has two simulations for that (Replica): one that only ever takes the
// ticks the host has told of, and one that is ahead, which is the one to
// draw.
class Ahead {
public:
    // Asks to follow, and to be told again what may be lost.
    explicit Ahead(std::shared_ptr<Link> link);

    // Takes what the host has told, and puts what is ahead right if it
    // was guessed wrong. Gives back, in order, all that was told that is
    // not only about how the simulation goes: the level, the sites, and
    // what is said to the players.
    [[nodiscard]] std::vector<HostMessage> hear();

    // One tick of the client's own, with what each of its players asks of
    // their character, by seat. It looks one tick further ahead, as a
    // rule, and asks the host for that tick; now and then two or more, or
    // none, to stay as far ahead of the host as the asking needs and no
    // further. It waits when the host has not been heard for two seconds.
    void tick(const std::map<Seat, game::Input>& asked);

    // The simulation as far ahead as it has been looked: nothing until the
    // host has said how its own stood.
    [[nodiscard]] const game::Simulation* simulation() const;
    // The simulation as the host last told of it.
    [[nodiscard]] const game::Simulation* told() const;
    // How each player looks at the world, by their character, as the host
    // last told of it: those whose clients have said.
    [[nodiscard]] const std::map<game::Entity, game::Look>& looks() const {
        return looks_;
    }

    [[nodiscard]] AheadStats stats() const;

private:
    // What a tick is taken with, as far as is known before the host tells
    // of it.
    struct Guess {
        game::Inputs inputs;
        game::Rules rules;
    };

    void take_told();
    void go_back();
    [[nodiscard]] Guess guess(std::uint64_t tick) const;
    void look_ahead(std::uint64_t tick);
    [[nodiscard]] int ticks_now();

    std::shared_ptr<Link> link_;
    // The simulation as the host has told of it, and the one ahead.
    std::unique_ptr<Replica> told_;
    std::unique_ptr<Replica> ahead_;
    // Ticks told that cannot be taken yet: one before them, or a site one
    // of them names, has not come.
    std::map<std::uint64_t, TickUpdate> waiting_;
    // The newest tick the host has told of at all.
    std::uint64_t seen_ = 0;
    // Which seat of the client's each of its characters is played from.
    std::map<game::Entity, Seat> seats_;
    // How each player looks at the world, as the host last told.
    std::map<game::Entity, game::Look> looks_;
    // What was asked for each tick ahead, by seat, and what each of those
    // ticks was taken with.
    std::map<std::uint64_t, std::map<Seat, game::Input>> sent_;
    std::map<std::uint64_t, Guess> guessed_;
    // What a tick that was not looked ahead to left unasked, to go with
    // what is asked next.
    std::map<Seat, game::Input> kept_;
    // What the last tick told of was taken with.
    Guess last_;
    // Whether a tick came out other than as it was guessed.
    bool wrong_ = false;
    // How far ahead of each tick the host found the client, at the least,
    // over the ticks told of since that was last acted on, and how many
    // those are; and how many ticks to wait before acting on it again,
    // since what is told for a while after is from before.
    std::optional<std::int64_t> least_early_;
    int watched_ = 0;
    int wait_ = 0;
    AheadStats stats_;
};

} // namespace session
