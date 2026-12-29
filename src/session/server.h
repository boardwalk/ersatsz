#pragma once

#include "session/link.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <vector>

// The host's side of a session: clients, their players and the ticks.
// docs/session.md explains how clients follow.
namespace session {

class Server;

// The times a second that a host sends packets to each client. Below the tick rate,
// several ticks share a packet, and a client hears of the others that much later.
inline constexpr std::uint32_t kDefaultSendRate = 20;
inline constexpr std::uint32_t kLowestSendRate = 5;
inline constexpr std::uint32_t kHighestSendRate = timing::TickRate::kHighest;

// The id of a client that has connected, which is never used again for another. Zero is
// no client.
struct ClientId {
    std::uint64_t value = 0;

    constexpr auto operator<=>(const ClientId&) const = default;
};

} // namespace session

// Written as its number.
template <> struct std::formatter<session::ClientId> : std::formatter<std::uint64_t> {
    auto format(session::ClientId id, std::format_context& context) const {
        return std::formatter<std::uint64_t>::format(id.value, context);
    }
};

namespace session {

// The server's view of the game. It must not depend on the clock or on
// devices, or machines would differ.
class Game {
public:
    Game() = default;
    virtual ~Game() = default;
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;
    Game(Game&&) = delete;
    Game& operator=(Game&&) = delete;

    // Called once, before anything else.
    virtual void set_server(Server& server) = 0;

    [[nodiscard]] virtual game::Simulation& get_simulation() = 0;

    virtual void add_client(ClientId client) = 0;
    virtual void remove_client(ClientId client) = 0;

    // Only messages that the session does not handle itself.
    virtual void handle_message(ClientId client, const ClientMessage& message) = 0;

    // Returns changes that the client needs besides the parts themselves: all
    // of them, or only those since the last call.
    [[nodiscard]] virtual std::vector<game::Change>
    collect_follower_changes(ClientId client, const std::vector<game::PartId>& parts, bool all) = 0;

    // For each group of characters, returns the parts that can affect them in
    // the next tick, lowest first.
    [[nodiscard]] virtual std::vector<std::vector<game::PartId>>
    find_parts_in_reach(const std::vector<std::vector<game::Entity>>& players) const = 0;
    // For characters that no player controls.
    virtual void add_inputs(game::Inputs& inputs) = 0;
    [[nodiscard]] virtual game::Rules get_rules() const = 0;
    // From kLowestSendRate to kHighestSendRate.
    [[nodiscard]] virtual std::uint32_t get_send_rate() const = 0;
    // The secret key that belongs to a saved world, if there is one.
    [[nodiscard]] virtual std::optional<std::array<std::uint8_t, 32>> get_host_secret() const = 0;
    virtual void finish_tick() = 0;
};

class Server {
public:
    // Creates the first client, which is in the same program.
    explicit Server(std::unique_ptr<Game> game);
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;
    Server(Server&&) = delete;
    Server& operator=(Server&&) = delete;

    [[nodiscard]] const std::shared_ptr<Link>& get_link() const {
        return clients_.front().link;
    }

    // A `trusted` client may try as many passwords as it likes. The first one is trusted.
    [[nodiscard]] std::shared_ptr<Link> connect(bool trusted = false);

    // Ignores the first client, which cannot leave.
    void disconnect(const Link& link);

    [[nodiscard]] std::size_t count_players() const {
        return players_.size();
    }

    // Clients in the same program can call this for an answer at once.
    void receive_messages();

    void run_tick();

    [[nodiscard]] const game::Simulation& get_simulation() const {
        return game_->get_simulation();
    }

    [[nodiscard]] std::uint32_t get_send_rate() const {
        return game_->get_send_rate();
    }

    [[nodiscard]] std::optional<std::array<std::uint8_t, 32>> get_host_secret() const {
        return game_->get_host_secret();
    }

    // The game calls the functions from here on.
    void send(ClientId client, HostMessage message);

    [[nodiscard]] bool is_trusted(ClientId client) const;

    // From now on, the inputs from this seat are for `entity`.
    void assign_seat(ClientId client, Seat seat, game::Entity entity);
    void clear_seat(ClientId client, Seat seat);

    // Followers will make the same change. `touched` is every part involved.
    // Without it, all followers make the change.
    void add_change(game::Change change, std::optional<std::vector<game::PartId>> touched);

private:
    // A tick that the client has not reported yet.
    struct UnconfirmedTick {
        SharedUpdate update;
        timing::Tick sent_at;
        std::uint32_t times_sent = 0;
    };

    struct Client {
        ClientId id;
        std::shared_ptr<Link> link;
        bool trusted = false;
        bool following = false;
        std::vector<game::PartId> held_parts;
        // False in the first tick after its FollowStarted, which has no inputs or rules.
        bool is_told = false;
        // The first few of changes_ were already in its FollowStarted.
        std::size_t known_changes = 0;
        bool resend = false;
        std::deque<UnconfirmedTick> unconfirmed;
        // In ticks. It falls only after enough faster replies in a row.
        std::optional<std::uint64_t> round_trip;
        std::uint32_t faster_replies = 0;
        timing::Tick last_measured;
        timing::Tick last_heard;
        // From its last report, until it is told.
        std::optional<std::int64_t> ticks_early;
    };

    struct SeatedPlayer {
        ClientId client;
        Seat seat;
        game::Entity entity;
        game::Input input;
        // Its inputs name their tick, so they wait in upcoming_inputs.
        bool names_ticks = false;
        std::map<timing::Tick, game::Input> upcoming_inputs;
        timing::Tick last_input_tick;
        game::Input last_input;
    };

    [[nodiscard]] Client* find_client(ClientId client);
    [[nodiscard]] SeatedPlayer* find_player(ClientId client, Seat seat);
    void receive_from(Client& client);
    void receive_input(SeatedPlayer& player, const Input& input) const;
    void measure_round_trip(Client& client, timing::Tick reported) const;
    void handle_follower_message(Client& client, const ClientMessage& message);
    void start_following(Client& client);
    [[nodiscard]] game::Input take_input(SeatedPlayer& player, timing::Tick tick);
    void send_with_resends(Client& client, const SharedUpdate& update) const;
    [[nodiscard]] std::uint64_t convert_to_ticks(double seconds) const;
    // For each client that follows, in order.
    [[nodiscard]] std::vector<std::vector<game::PartId>> find_held_parts() const;
    // Clients that held the same parts before, and hold the same now, get the same update.
    struct Group {
        std::vector<game::PartId> old_parts;
        std::vector<game::PartId> parts;
        bool is_told = false;
        std::size_t known_changes = 0;

        auto operator<=>(const Group&) const = default;
    };
    struct GroupUpdate {
        TickUpdate update;
        std::vector<ClientId> clients;
        // Changes for one client only, which then gets a copy with them.
        std::map<ClientId, std::vector<game::Change>> own_changes;
    };
    using Updates = std::map<Group, GroupUpdate>;
    [[nodiscard]] Updates begin_updates(const game::Inputs& inputs, const game::Rules& rules);
    // These fill in what comes before and after the step.
    [[nodiscard]] TickUpdate begin_update(const Group& group) const;
    void finish_update(const std::vector<game::PartId>& parts, TickUpdate& update) const;
    void send_updates(Updates updates);
    void send_update(Client& client, const SharedUpdate& update) const;

    std::unique_ptr<Game> game_;
    std::vector<Client> clients_;
    ClientId last_client_id_;
    std::vector<SeatedPlayer> players_;
    struct RecordedChange {
        game::Change change;
        std::optional<std::vector<game::PartId>> touched_parts;
        bool during_tick = false;
    };
    std::vector<RecordedChange> changes_;
    // From the last tick. Every client was told those in the parts that it held.
    struct ToldInput {
        game::PartId part;
        game::Input input;
    };
    std::map<game::Entity, ToldInput> told_inputs_;
    std::optional<game::Rules> told_rules_;
    bool stepping_ = false;
};

} // namespace session
