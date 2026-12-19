#pragma once

#include "client/stage.h"
#include "host/host.h"
#include "host/link.h"
#include "sim/sim.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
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

    // Asks the host for something other than what a character does in a
    // tick.
    virtual void ask(const host::Asked& asked) = 0;

    // What the host has told that is for the stage, in order, since this
    // was last taken: all but how the simulation goes.
    [[nodiscard]] virtual std::vector<host::Told> told() = 0;

    // One tick, with what each player asks of their character, by seat.
    // `looks` is how each of them looks at the world as they ask, which
    // goes to the host with it and changes nothing.
    virtual void tick(const std::map<host::Seat, sim::Input>& asked,
                      const std::map<host::Seat, host::Look>& looks) = 0;

    // How the player of a character looked at the world, where that is
    // known and is to be drawn as it was: of a recording being played. No
    // other way says.
    [[nodiscard]] virtual std::optional<host::Look> look_of(sim::CharacterId /*character*/) const {
        return std::nullopt;
    }

    // Whether the host is this program's own: then whoever plays here runs
    // it, and may do what on another's host only some accounts may, as to
    // fly.
    [[nodiscard]] virtual bool runs_host() const {
        return true;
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

    // What has gone between the client and the host since this was last
    // taken, as a recording keeps it (client/tape.h): nothing from a way
    // that is not being recorded.
    [[nodiscard]] virtual std::optional<std::string> taped() {
        return std::nullopt;
    }

    // What a recording kept of a frame, for the way of a recording being
    // played to play back as the frame's ticks are taken: no other takes
    // notice.
    virtual void play(std::string_view /*taped*/) {}

    // Whether a recording being played has not gone as it went: some of
    // it could not be read, or a tick came out other than as it did.
    [[nodiscard]] virtual bool astray() const {
        return false;
    }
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
    // found or did not let the client in; and then why.
    [[nodiscard]] virtual std::unique_ptr<Reach> take() = 0;
    [[nodiscard]] virtual const std::string& why() const = 0;
};

// Begins finding a host. Nothing, and `why` says why, if there is no such
// machine to look for.
[[nodiscard]] std::unique_ptr<Finding> find_host(const JoinSetup& setup, std::string& why);

// The way to a host found over the transport, found before this gives back.
// Nothing, having said why, if it is not found, does not let the client
// in, or does not say how things stand.
[[nodiscard]] std::unique_ptr<Reach> reach_joined(const JoinSetup& setup);

// The way of a recording being played: no host, only what one told, as a
// recording kept it, which leaves the client's simulation as it was at
// each tick. `before` is what was kept from before the first frame, and
// the rest comes a frame at a time (Reach::play); the level is made with
// the map of the world read from `map`. Nothing, having said why, if what
// was kept does not say how the world stood.
[[nodiscard]] std::unique_ptr<Reach> reach_replayed(std::string_view before,
                                                    const std::string& map);

// The stage of a client of a host reached by `reach`, whose players are
// who `who` says or are asked; what they have remembered of who they are is
// in `own`. Nothing, having said why, if the first is said and is not let
// in.
[[nodiscard]] std::unique_ptr<Stage>
make_reached_stage(render::Renderer& renderer, std::unique_ptr<Reach> reach, const Who& who,
                   std::optional<std::filesystem::path> own, bool steady);

} // namespace client
