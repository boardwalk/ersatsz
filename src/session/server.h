#pragma once

#include "session/link.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <vector>

// The host's half of a session: the clients and their links, the seats
// their players sit in, when what a player asks is taken, the stepping of
// the simulation a tick at a time, and the telling of each tick to those
// that follow it. It is the same whatever the game is.
//
// The game is something it is given (Game): it has the simulation and
// every rule there is, and the server asks it the few things below. What
// the game wants said or done it asks the server for in turn.
namespace session {

class Server;

// Which client of a server: a number the server gives it, and no other
// client ever has.
using ClientId = std::uint64_t;

// What a server asks of the game it runs. Nothing here draws, hears a
// device or reads the clock: every machine that plays the same world has
// to step it the same.
class Game {
public:
    Game() = default;
    virtual ~Game() = default;
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;
    Game(Game&&) = delete;
    Game& operator=(Game&&) = delete;

    // The server the game is run by, said once before anything else is
    // asked of it: what the game tells and does goes through it.
    virtual void run_by(Server& server) = 0;

    // The simulation, which the server steps.
    [[nodiscard]] virtual game::Simulation& simulation() = 0;

    // A client has come, and is to be told whatever a new one is told;
    // and one has gone, whose players leave.
    virtual void came(ClientId client) = 0;
    virtual void went(ClientId client) = 0;

    // A client has asked something that is the game's own to answer.
    virtual void asked(ClientId client, const Asked& asked) = 0;

    // What one that begins to follow the simulation has to do to its own
    // before it is made to stand as the host's does, in order.
    [[nodiscard]] virtual std::vector<game::Change> before() const = 0;

    // Before a tick: what the game itself asks in it, over what the players
    // have asked, as where something plays for a player; and the rules the
    // tick is taken by. After it: whatever the game does with how the
    // simulation now stands.
    virtual void asks(game::Inputs& inputs) = 0;
    [[nodiscard]] virtual game::Rules rules() const = 0;
    virtual void ticked() = 0;
};

class Server {
public:
    // A server running a game, with one client: the one in its own
    // program, which is whoever runs it.
    explicit Server(std::unique_ptr<Game> game);
    // What was asked last is heard before the game goes.
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;
    Server(Server&&) = delete;
    Server& operator=(Server&&) = delete;

    // The way to the server for its first client, which is in its own
    // program.
    [[nodiscard]] const std::shared_ptr<Link>& link() const {
        return clients_.front().link;
    }

    // Another client's way to the server. The players of a `trusted`
    // client are whoever runs the host, as the first client's are: what
    // that lets them do is the game's to say.
    [[nodiscard]] std::shared_ptr<Link> connect(bool trusted = false);

    // A client has gone, and its link with it: its players leave, and it
    // is told nothing more. Not the first client, which is the server's
    // own program's.
    void disconnect(const Link& link);

    // How many players are seated.
    [[nodiscard]] std::size_t players() const {
        return seats_.size();
    }

    // Takes what each client has asked, in order. What a player asks of
    // the simulation is for the next tick, or the tick it names; how they
    // look at the world is kept to pass on; what a follower asks is
    // answered; and everything else is the game's to answer, at once. A
    // client in the server's own program has it hear as soon as it has
    // asked for something it goes on from.
    void hear();

    // One tick, having heard what was asked: the simulation is stepped
    // with what each seated player asked, those that follow are told, and
    // the game does what it does after a tick.
    void tick();

    // The simulation. A client in the server's own program draws from it
    // as it stands.
    [[nodiscard]] const game::Simulation& simulation() const {
        return game_->simulation();
    }

    // ---- For the game ----

    // Tells a client something, or every client.
    void tell(ClientId client, Told told);
    void tell_all(const Told& told);

    // Whether a client is whoever runs the host.
    [[nodiscard]] bool trusted(ClientId client) const;

    // The player in a seat of a client's plays something in the
    // simulation from now on: what they ask each tick is asked of it. And
    // they play nothing. The client is told either.
    void seat(ClientId client, Seat seat, game::Entity entity);
    void unseat(ClientId client, Seat seat);

    // The game has done something to the simulation between ticks: those
    // that follow are told with the next tick, to do the same.
    void did(game::Change change);

private:
    // A tick a client has been told and has not said it has: at which tick
    // it was last told, and how many times it has been.
    struct Unsaid {
        Ticked ticked;
        std::uint64_t told_at = 0;
        std::uint32_t times = 0;
    };

    // A client: its link, and whether it is whoever runs the host. For one
    // that follows the simulation, how many of the changes since the last
    // tick it need not be told, since they had been made when it was told
    // how the simulation stood. One that is told again keeps the ticks it
    // has not said it has; how many ticks its word that it has one has
    // taken to come back, at the most lately, once any has, with how many
    // times in a row it has since come sooner; the tick at which it was
    // last heard from; and how far ahead it has said it has looked, once
    // it has.
    struct Client {
        ClientId id = 0;
        std::shared_ptr<Link> link;
        bool trusted = false;
        bool follows = false;
        std::size_t knows = 0;
        bool again = false;
        std::deque<Unsaid> unsaid;
        std::optional<std::uint64_t> behind;
        std::uint32_t sooner = 0;
        std::uint64_t heard_at = 0;
        std::optional<std::uint64_t> ahead;
    };

    // A player who is seated: whose they are, their seat there and what
    // they play; what they ask of it in the next tick, or, from a client
    // that says which tick it means, what is asked for each tick to come,
    // the last tick whose asking was taken, what was asked then, and for
    // how many ticks that has been gone on with since; and how they look
    // at the world, as their client last said and as those who follow
    // were last told.
    struct Sitting {
        ClientId client = 0;
        Seat seat = 0;
        game::Entity entity = 0;
        game::Input input;
        bool stamped = false;
        std::map<std::uint64_t, game::Input> ahead;
        std::uint64_t taken_to = 0;
        game::Input held;
        int held_for = 0;
        std::optional<game::Look> look;
        std::optional<game::Look> look_told;
    };

    [[nodiscard]] Client* client_of(ClientId client);
    [[nodiscard]] Sitting* sitting(ClientId client, Seat seat);
    void hear(Client& client);
    void hear_input(Sitting& sitting, const Input& input) const;
    void hear_follower(Client& client, const Asked& asked);
    // What is asked of what a player plays in the tick that leaves the
    // simulation at `tick`.
    [[nodiscard]] static game::Input asked_of(Sitting& sitting, std::uint64_t tick);
    static void tell_again(Client& client, Ticked ticked);
    // Tells the clients that follow of the tick just taken.
    void tell_tick(const game::Inputs& inputs, const game::Rules& rules);

    std::unique_ptr<Game> game_;
    // The clients, the first in the server's own program.
    std::vector<Client> clients_;
    ClientId last_client_ = 0;
    // The players who are seated, in the order they were.
    std::vector<Sitting> seats_;
    // What has been done to the simulation since the last tick, in order.
    std::vector<game::Change> changes_;
};

} // namespace session
