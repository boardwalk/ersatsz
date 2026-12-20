#include "session/server.h"

#include "logging/logging.h"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <utility>
#include <variant>

namespace session {

namespace {

const logging::Tag kLog("session");

} // namespace

Server::Server(std::unique_ptr<Game> game) : game_(std::move(game)) {
    game_->run_by(*this);
    static_cast<void>(connect(true));
    // Nobody follows yet: whoever does is told how all this left things.
    changes_.clear();
}

Server::~Server() {
    try {
        // Something asked and not heard yet is not lost: where a character
        // is to be put, for one.
        hear();
    } catch (const std::exception& error) {
        logging::error(kLog, "what was asked last was not heard: {}", error.what());
    }
    // The game goes before its clients do.
    game_.reset();
}

std::shared_ptr<Link> Server::connect(bool trusted) {
    Client client;
    client.id = ++last_client_;
    client.link = std::make_shared<Link>();
    client.trusted = trusted;
    const ClientId id = client.id;
    const std::shared_ptr<Link> link = clients_.emplace_back(std::move(client)).link;
    game_->came(id);
    return link;
}

void Server::disconnect(const Link& link) {
    if (clients_.empty() || clients_.front().link.get() == &link) {
        return;
    }
    const auto gone = std::ranges::find_if(
        clients_, [&](const Client& each) { return each.link.get() == &link; });
    if (gone == clients_.end()) {
        return;
    }
    const ClientId id = gone->id;
    game_->went(id);
    std::erase_if(seats_, [&](const Sitting& each) { return each.client == id; });
    std::erase_if(clients_, [&](const Client& each) { return each.id == id; });
}

Server::Client* Server::client_of(ClientId client) {
    const auto found = std::ranges::find(clients_, client, &Client::id);
    return found == clients_.end() ? nullptr : &*found;
}

Server::Sitting* Server::sitting(ClientId client, Seat seat) {
    const auto found = std::ranges::find_if(
        seats_, [&](const Sitting& each) { return each.client == client && each.seat == seat; });
    return found == seats_.end() ? nullptr : &*found;
}

void Server::tell(ClientId client, Told told) {
    if (Client* whose = client_of(client)) {
        whose->link->told.push_back(std::move(told));
    }
}

void Server::tell_all(const Told& told) {
    for (const Client& client : clients_) {
        client.link->told.push_back(told);
    }
}

bool Server::trusted(ClientId client) const {
    const auto found = std::ranges::find(clients_, client, &Client::id);
    return found != clients_.end() && found->trusted;
}

void Server::seat(ClientId client, Seat seat, game::Entity entity) {
    std::erase_if(seats_,
                  [&](const Sitting& each) { return each.client == client && each.seat == seat; });
    Sitting sat;
    sat.client = client;
    sat.seat = seat;
    sat.entity = entity;
    seats_.push_back(std::move(sat));
    tell(client, Seated{.seat = seat, .entity = entity});
}

void Server::unseat(ClientId client, Seat seat) {
    const std::size_t gone = std::erase_if(
        seats_, [&](const Sitting& each) { return each.client == client && each.seat == seat; });
    if (gone > 0) {
        tell(client, Unseated{.seat = seat});
    }
}

void Server::did(game::Change change) {
    changes_.push_back(std::move(change));
}

void Server::hear() {
    for (Client& client : clients_) {
        hear(client);
    }
}

void Server::hear(Client& client) {
    // The link stays where it is, whatever becomes of the clients.
    const std::shared_ptr<Link> link = client.link;
    const ClientId id = client.id;
    for (; !link->asked.empty(); link->asked.pop_front()) {
        const Asked& asked = link->asked.front();
        if (const auto* input = std::get_if<Input>(&asked)) {
            if (Sitting* sat = sitting(id, input->seat)) {
                hear_input(*sat, *input);
            }
        } else if (const auto* looked = std::get_if<Looked>(&asked)) {
            // Only passed on: see tell_tick.
            if (Sitting* sat = sitting(id, looked->seat)) {
                sat->look = looked->look;
            }
        } else if (std::holds_alternative<Follow>(asked) ||
                   std::holds_alternative<Reached>(asked)) {
            if (Client* whose = client_of(id)) {
                hear_follower(*whose, asked);
            }
        } else {
            game_->asked(id, asked);
        }
    }
}

// What a player asks: for the next tick, or for a tick it names. Whatever
// is sent twice, to be sure of it, counts once; and what is for a tick too
// far off to be meant, or more than would ever wait, is passed by.
void Server::hear_input(Sitting& sitting, const Input& input) const {
    constexpr std::uint64_t kFurthest = std::uint64_t{10} * game::kTicksPerSecond;
    constexpr std::size_t kMostWaiting = 256;
    sitting.stamped = input.tick != 0;
    if (!sitting.stamped) {
        sitting.input = input.input;
    } else if (input.tick > sitting.taken_to &&
               input.tick <= game_->simulation().tick() + kFurthest &&
               sitting.ahead.size() < kMostWaiting) {
        sitting.ahead.emplace(input.tick, input.input);
    }
}

// What a client asks so as to follow the simulation with one of its own.
void Server::hear_follower(Client& client, const Asked& asked) {
    if (const auto* reached = std::get_if<Reached>(&asked)) {
        // How many of its last words in a row have to come sooner than the
        // longest lately for that to be taken for a tick less.
        constexpr std::uint32_t kSooner = 16;
        const std::uint64_t now = game_->simulation().tick();
        client.heard_at = now;
        // How long the telling of a tick and the client's word of it took,
        // there and back: by the newest tick it has been told of, if that
        // was told once. One told again might have been had by either
        // telling. What is waited before a tick is taken for lost goes up
        // to the longest at once, and comes down slowly.
        const auto newest = std::ranges::lower_bound(
            client.unsaid, reached->seen, {}, [](const Unsaid& each) { return each.ticked.tick; });
        if (newest != client.unsaid.end() && newest->ticked.tick == reached->seen &&
            newest->times == 1) {
            const std::uint64_t took = now - reached->seen;
            if (!client.behind || took > *client.behind) {
                client.behind = took;
                client.sooner = 0;
            } else if (took < *client.behind && ++client.sooner >= kSooner) {
                client.behind = *client.behind - 1;
                client.sooner = 0;
            }
        }
        // What it has, it need not be told again. One may come after a
        // later one: the furthest counts.
        while (!client.unsaid.empty() && client.unsaid.front().ticked.tick <= reached->told) {
            client.unsaid.pop_front();
        }
        client.ahead = std::max(client.ahead.value_or(0), reached->ahead);
    } else if (const auto* follow = std::get_if<Follow>(&asked);
               follow != nullptr && !client.follows) {
        // As the simulation stands, with all that has been done to it
        // since the last tick: of that, it is not told again.
        client.follows = true;
        client.again = follow->again;
        client.knows = changes_.size();
        client.heard_at = game_->simulation().tick();
        Began began{
            .before = game_->before(),
            .snapshot = game_->simulation().save(),
            .looks = {},
        };
        for (const Sitting& each : seats_) {
            if (each.look) {
                began.looks.push_back({.character = each.entity, .look = *each.look});
            }
        }
        client.link->told.emplace_back(std::move(began));
    }
}

void Server::tick() {
    hear();
    game::Simulation& simulation = game_->simulation();
    game::Inputs inputs;
    const std::uint64_t next = simulation.tick() + 1;
    for (Sitting& each : seats_) {
        const game::Input asked = asked_of(each, next);
        // Not of something that is out of the simulation for now.
        if (simulation.has(each.entity)) {
            inputs[each.entity] = asked;
        }
    }
    game_->asks(inputs);
    const game::Rules rules = game_->rules();
    simulation.step(inputs, rules);
    tell_tick(inputs, rules);
    game_->ticked();
}

game::Input Server::asked_of(Sitting& sitting, std::uint64_t tick) {
    if (!sitting.stamped) {
        return std::exchange(sitting.input, {});
    }
    // Everything asked for this tick and for those before it, which came
    // too late for them: taken now, together.
    bool any = false;
    game::Input asked;
    while (!sitting.ahead.empty() && sitting.ahead.begin()->first <= tick) {
        const game::Input each = sitting.ahead.begin()->second;
        asked = any ? game::merged(asked, each) : each;
        any = true;
        sitting.taken_to = sitting.ahead.begin()->first;
        sitting.ahead.erase(sitting.ahead.begin());
    }
    if (any) {
        sitting.held = asked;
        sitting.held_for = 0;
        return asked;
    }
    // Nothing has come for it: it goes on as it was, for half a second.
    constexpr int kGoesOn = game::kTicksPerSecond / 2;
    if (sitting.held_for < kGoesOn) {
        sitting.held_for += 1;
        return sitting.held;
    }
    return {};
}

// Tells a client that is told again of a tick, and with it those of the
// ticks it has not said it has that are overdue: told longer ago than its
// word that it has a tick takes to come back, with a little to spare. One
// that is still on its way, or whose word is, is not told again: with
// nothing lost, every tick is told once. The oldest first, since a client
// takes them in order, and no more than a few at once.
//
// A client that has not been heard from for a while may not be there to
// hear: it is told only the oldest again, so that when it is heard from
// it is told the rest, and nothing is poured down a way that is shut.
void Server::tell_again(Client& client, Ticked ticked) {
    constexpr std::uint64_t kSpare = 2;
    constexpr std::uint64_t kUnknown = 30;
    constexpr std::size_t kMost = 40;
    const std::uint64_t now = ticked.tick;
    const std::uint64_t overdue = client.behind.value_or(kUnknown) + kSpare;
    const std::size_t most = now - client.heard_at > 2 * overdue ? 1 : kMost;
    std::size_t again = 0;
    for (Unsaid& each : client.unsaid) {
        if (again >= most) {
            break;
        }
        if (now - each.told_at > overdue) {
            client.link->told.emplace_back(each.ticked);
            each.told_at = now;
            each.times += 1;
            again += 1;
        }
    }
    client.link->told.emplace_back(ticked);
    client.unsaid.push_back({.ticked = std::move(ticked), .told_at = now, .times = 1});
}

// Those that follow are told the tick: what was done since the one before,
// and what it was taken with. One that is told again is told some of the
// ticks it has not said it has, too; one that has said nothing for ten
// seconds is told that it is told no more.
void Server::tell_tick(const game::Inputs& inputs, const game::Rules& rules) {
    constexpr std::size_t kMostUnsaid = std::size_t{10} * game::kTicksPerSecond;
    const game::Simulation& simulation = game_->simulation();
    const std::uint64_t tick = simulation.tick();
    // How each player whose way of looking at the world has changed looks
    // at it now.
    std::vector<Looking> looks;
    for (Sitting& each : seats_) {
        if (each.look && each.look != each.look_told) {
            looks.push_back({.character = each.entity, .look = *each.look});
            each.look_told = each.look;
        }
    }
    const std::uint64_t hash = simulation.hash();
    for (Client& client : clients_) {
        if (client.follows) {
            const auto first = changes_.begin() + static_cast<std::ptrdiff_t>(client.knows);
            Ticked ticked{
                .tick = tick,
                .changes = {first, changes_.end()},
                .inputs = inputs,
                .rules = rules,
                .hash = hash,
                .early = std::nullopt,
                .looks = looks,
            };
            if (client.ahead) {
                ticked.early =
                    static_cast<std::int64_t>(*client.ahead) - static_cast<std::int64_t>(tick);
            }
            if (!client.again) {
                client.link->told.emplace_back(std::move(ticked));
            } else if (client.unsaid.size() >= kMostUnsaid) {
                // Given up on, and told so, which is not lost on the way.
                client.follows = false;
                client.unsaid.clear();
                client.link->told.emplace_back(Dropped{});
            } else {
                tell_again(client, std::move(ticked));
            }
        }
        client.knows = 0;
    }
    changes_.clear();
}

} // namespace session
