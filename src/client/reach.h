#pragma once

#include "client/stage.h"
#include "host/host.h"
#include "host/link.h"
#include "sim/sim.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace client {

// A stage's way to its host: it asks, it is told, it has ticks taken, and
// it has a simulation to draw from. What the stage does is the same
// whether the host is right here or some way off; what differs is when
// what it asked for has happened.
class Reach {
public:
    Reach() = default;
    virtual ~Reach() = default;
    Reach(const Reach&) = delete;
    Reach& operator=(const Reach&) = delete;
    Reach(Reach&&) = delete;
    Reach& operator=(Reach&&) = delete;

    // Whether the host goes on when none of the stage's own players is in
    // the world: not one that only they play in, which waits for them.
    [[nodiscard]] virtual bool goes_on() const = 0;

    // Asks the host for something other than what a character does in a
    // tick.
    virtual void ask(const host::Asked& asked) = 0;

    // What the host has told that is for the stage, in order, since this
    // was last taken: all but how the simulation goes.
    [[nodiscard]] virtual std::vector<host::Told> told() = 0;

    // One tick, with what each player asks of their character, by seat.
    virtual void tick(const std::map<host::Seat, sim::Input>& asked) = 0;

    // Whether the stage's players may fly: on a host that keeps accounts,
    // only those of an account that is let to. And the character the first
    // player plays unless one is asked for: the first of their account's,
    // if the host keeps accounts and it has any.
    [[nodiscard]] virtual bool may_fly() const {
        return true;
    }
    [[nodiscard]] virtual std::optional<std::uint64_t> usual_character() const {
        return std::nullopt;
    }

    // Lets a tick's time go by, for whoever takes ticks one after another
    // while waiting for the host: nothing, with a host in this program,
    // which goes on as the ticks do.
    virtual void wait() {}

    // The simulation to draw from: the host's own, or the client's, looked
    // ahead of a host some way off.
    [[nodiscard]] virtual const sim::Simulation& simulation() const = 0;

    // How things stand between the client and the host, for the readout:
    // nothing to say of a host right here.
    [[nodiscard]] virtual std::vector<std::string> status() const = 0;
};

// The way to a host in this program, which goes with it: as it is, or made
// out to be some way off, with all between them as it would be between
// two machines; and with others let in over the transport, if that is
// asked. Nothing, having said why, if a host some way off does not say
// how things stand, or the port others are to find it on cannot be had.
[[nodiscard]] std::unique_ptr<Reach> reach_to(std::unique_ptr<host::Host> host,
                                              const Reaching& how);

// A host being found over the transport, a tick at a time, so that whoever
// looks for it can go on drawing meanwhile.
class Finding {
public:
    Finding() = default;
    virtual ~Finding() = default;
    Finding(const Finding&) = delete;
    Finding& operator=(const Finding&) = delete;
    Finding(Finding&&) = delete;
    Finding& operator=(Finding&&) = delete;

    // One tick of it. False once it is over, found or not.
    [[nodiscard]] virtual bool step() = 0;
    // What it is about, a few words.
    [[nodiscard]] virtual std::string doing() const = 0;
    // The way to the host, once it is over: nothing if the host was not
    // found, did not let the client in, or does not know the player; and
    // then why.
    [[nodiscard]] virtual std::unique_ptr<Reach> take() = 0;
    [[nodiscard]] virtual const std::string& why() const = 0;
};

// Whether what was kept of the player's password is there for the host and
// the account that joining is set up for: then joining needs none typed.
[[nodiscard]] bool login_kept(const JoinSetup& setup);

// Begins finding a host. Nothing, and `why` says why, if there is no such
// machine to look for.
[[nodiscard]] std::unique_ptr<Finding> find_host(const JoinSetup& setup, std::string& why);

// The way to a host found over the transport, found before this gives back.
// Nothing, having said why, if it is not found, does not let the client
// in, does not say how things stand, or does not know the player.
[[nodiscard]] std::unique_ptr<Reach> reach_joined(const JoinSetup& setup);

// The stage of a client of a host reached by `reach`: its first player
// plays `character`, or the first of their account's, or a new one.
// Nothing if they are not let in.
[[nodiscard]] std::unique_ptr<Stage> make_reached_stage(render::Renderer& renderer,
                                                        std::unique_ptr<Reach> reach,
                                                        std::optional<std::uint64_t> character,
                                                        bool steady);

} // namespace client
