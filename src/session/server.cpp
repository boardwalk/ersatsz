#include "session/server.h"

#include "logging/logging.h"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <utility>
#include <variant>

namespace session {

namespace {

bool among(const std::vector<game::PartId>& parts, game::PartId part) {
    return std::ranges::binary_search(parts, part);
}

// Puts a part among others that are in order, if it is not there.
void add_to(std::vector<game::PartId>& parts, game::PartId part) {
    const auto at = std::ranges::lower_bound(parts, part);
    if (at == parts.end() || *at != part) {
        parts.insert(at, part);
    }
}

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

void Server::tell(ClientId client, HostMessage told) {
    if (Client* whose = client_of(client)) {
        whose->link->told.push_back(std::move(told));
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
    tell(client, SeatAssigned{.seat = seat, .entity = entity});
}

void Server::unseat(ClientId client, Seat seat) {
    const std::size_t gone = std::erase_if(
        seats_, [&](const Sitting& each) { return each.client == client && each.seat == seat; });
    if (gone > 0) {
        tell(client, SeatCleared{.seat = seat});
    }
}

void Server::did(game::Change change, std::optional<std::vector<game::PartId>> touched) {
    changes_.push_back({
        .change = std::move(change),
        .touched = std::move(touched),
        .begins = stepping_,
    });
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
        const ClientMessage& asked = link->asked.front();
        if (const auto* input = std::get_if<Input>(&asked)) {
            if (Sitting* sat = sitting(id, input->seat)) {
                hear_input(*sat, *input);
            }
        } else if (const auto* looked = std::get_if<LookUpdate>(&asked)) {
            // Only passed on: see tell_tick.
            if (Sitting* sat = sitting(id, looked->seat)) {
                sat->look = looked->look;
            }
        } else if (std::holds_alternative<Follow>(asked) ||
                   std::holds_alternative<FollowProgress>(asked)) {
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
               input.tick <= game_->simulation().get_tick() + kFurthest &&
               sitting.ahead.size() < kMostWaiting) {
        sitting.ahead.emplace(input.tick, input.input);
    }
}

// What a client asks so as to follow the simulation with one of its own.
void Server::hear_follower(Client& client, const ClientMessage& asked) {
    if (const auto* reached = std::get_if<FollowProgress>(&asked)) {
        // How many of its last words in a row have to come sooner than the
        // longest lately for that to be taken for a tick less.
        constexpr std::uint32_t kSooner = 16;
        const std::uint64_t now = game_->simulation().get_tick();
        client.heard_at = now;
        // How long the telling of a tick and the client's word of it took,
        // there and back: by the newest tick it has been told of, if that
        // was told once. One told again might have been had by either
        // telling. What is waited before a tick is taken for lost goes up
        // to the longest at once, and comes down slowly.
        const auto newest =
            std::ranges::lower_bound(client.unsaid, reached->newest, {},
                                     [](const Unsaid& each) { return each.ticked.tick; });
        if (newest != client.unsaid.end() && newest->ticked.tick == reached->newest &&
            newest->times == 1) {
            const std::uint64_t took = now - reached->newest;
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
        while (!client.unsaid.empty() && client.unsaid.front().ticked.tick <= reached->received) {
            client.unsaid.pop_front();
        }
        client.ahead = std::max(client.ahead.value_or(0), reached->predicted);
    } else if (const auto* follow = std::get_if<Follow>(&asked);
               follow != nullptr && !client.follows) {
        client.again = follow->resend;
        begin_following(client);
    }
}

// A client begins to follow: it is told how the simulation stands, in the
// parts its players' characters reach, with all that has been done to it
// since the last tick: of that, it is not told again.
void Server::begin_following(Client& client) {
    client.follows = true;
    client.knows = changes_.size();
    client.heard_at = game_->simulation().get_tick();
    const std::vector<std::vector<game::PartId>> held = parts_held();
    const auto before = std::ranges::find(clients_, client.id, &Client::id);
    const auto which = std::ranges::count_if(clients_.begin(), before,
                                             [](const Client& each) { return each.follows; });
    client.holds = held.at(static_cast<std::size_t>(which));
    const game::Simulation& simulation = game_->simulation();
    const std::vector<game::PartId> occupied = simulation.get_occupied_columns();
    FollowStarted began{
        .changes = game_->holding(client.id, client.holds, true),
        .tick = simulation.get_tick(),
        .held_parts = client.holds,
        .parts = {},
        .looks = {},
    };
    // Those with anything in them, whole.
    for (const game::PartId part : client.holds) {
        if (std::ranges::binary_search(occupied, part)) {
            began.parts.push_back(simulation.save_column(part));
        }
    }
    // How the players of the characters in those parts look at the world:
    // told now, and not again until it changes.
    client.looks.clear();
    began.looks = looks_for(client);
    client.link->told.emplace_back(std::move(began));
}

void Server::tick() {
    hear();
    game::Simulation& simulation = game_->simulation();
    game::Inputs inputs;
    const std::uint64_t next = simulation.get_tick() + 1;
    for (Sitting& each : seats_) {
        const game::Input asked = asked_of(each, next);
        // Not of something that is out of the simulation for now.
        if (simulation.has_character(each.entity)) {
            inputs[each.entity] = asked;
        }
    }
    game_->asks(inputs);
    const game::Rules rules = game_->rules();
    std::vector<TickUpdate> begun = before_tick(inputs);
    stepping_ = true;
    simulation.step(inputs, rules);
    stepping_ = false;
    tell_tick(std::move(begun), rules);
    game_->ticked();
}

std::vector<std::vector<game::PartId>> Server::parts_held() const {
    std::vector<std::vector<game::Entity>> players;
    for (const Client& client : clients_) {
        if (!client.follows) {
            continue;
        }
        std::vector<game::Entity>& theirs = players.emplace_back();
        for (const Sitting& each : seats_) {
            if (each.client == client.id && game_->simulation().has_character(each.entity)) {
                theirs.push_back(each.entity);
            }
        }
    }
    return game_->parts(players);
}

// What a client is told of a tick before the tick itself, given the parts
// it held and those it holds now: see TickUpdate.
TickUpdate Server::before_for(const Client& client, const std::vector<game::PartId>& was,
                              const std::vector<game::PartId>& occupied) const {
    const game::Simulation& simulation = game_->simulation();
    const std::vector<game::PartId>& holds = client.holds;
    TickUpdate ticked;
    std::ranges::copy_if(was, std::back_inserter(ticked.dropped_parts),
                         [&](game::PartId part) { return !among(holds, part); });
    // What was done between ticks: told, if it had to do only with parts
    // the client held and holds; and if not, what it holds of the parts
    // that were touched is given whole. Nor is it told what touched a part
    // that is given whole in any case: what was done to that before, it
    // may not have been told.
    std::vector<game::PartId> whole;
    for (std::size_t done = client.knows; done < changes_.size(); ++done) {
        const Done& each = changes_[done];
        const bool told =
            !each.touched || std::ranges::all_of(*each.touched, [&](game::PartId part) {
                return among(was, part) && among(holds, part) && !among(whole, part);
            });
        if (told) {
            ticked.changes.push_back(each.change);
            continue;
        }
        for (const game::PartId part : *each.touched) {
            if (among(holds, part)) {
                add_to(whole, part);
            }
        }
    }
    // What it comes to hold: whole, if there is anything in it; and if
    // not, it wakes as the tick begins, which it is told.
    for (const game::PartId part : holds) {
        if (among(was, part)) {
            continue;
        }
        if (among(occupied, part)) {
            add_to(whole, part);
        } else {
            ticked.empty_parts.push_back(part);
        }
    }
    for (const game::PartId part : whole) {
        ticked.full_parts.push_back(simulation.save_column(part));
    }
    // And what goes with the parts it now holds, which is the game's.
    std::ranges::move(game_->holding(client.id, holds, false), std::back_inserter(ticked.changes));
    return ticked;
}

std::vector<TickUpdate> Server::before_tick(const game::Inputs& inputs) {
    const game::Simulation& simulation = game_->simulation();
    const std::vector<game::PartId> occupied = simulation.get_occupied_columns();
    // The part each character that is asked something is in, as the tick
    // begins.
    std::map<game::Entity, game::PartId> over;
    for (const auto& [entity, input] : inputs) {
        if (simulation.has_character(entity)) {
            over[entity] = game::get_part(simulation, entity);
        }
    }
    std::vector<std::vector<game::PartId>> held = parts_held();
    std::vector<TickUpdate> begun(clients_.size());
    std::size_t following = 0;
    for (std::size_t which = 0; which < clients_.size(); ++which) {
        Client& client = clients_[which];
        if (!client.follows) {
            continue;
        }
        const std::vector<game::PartId> was =
            std::exchange(client.holds, std::move(held[following]));
        following += 1;
        TickUpdate& ticked = begun[which];
        ticked = before_for(client, was, occupied);
        for (const auto& [entity, part] : over) {
            if (among(client.holds, part)) {
                ticked.inputs.emplace(entity, inputs.at(entity));
            }
        }
        client.knows = 0;
    }
    changes_.clear();
    return begun;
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
        asked = any ? game::merge_inputs(asked, each) : each;
        any = true;
        sitting.taken_to = sitting.ahead.begin()->first;
        sitting.ahead.erase(sitting.ahead.begin());
    }
    if (any) {
        sitting.held = game::predict_input(asked);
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
void Server::tell_again(Client& client, TickUpdate ticked) {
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
// What a client is told of a tick that came of taking it, for the parts
// it holds: what the beginning of the tick brought to them; and those
// that something came into from a part it does not hold, whole.
void Server::after_for(const Client& client, TickUpdate& ticked) const {
    const game::Simulation& simulation = game_->simulation();
    for (const Done& each : changes_) {
        if (!each.touched || std::ranges::all_of(*each.touched, [&](game::PartId part) {
                return among(client.holds, part);
            })) {
            ticked.start_changes.push_back(each.change);
        }
    }
    std::vector<game::PartId> again;
    for (const auto& [from, to] : simulation.get_crossings()) {
        if (among(client.holds, to) && !among(client.holds, from)) {
            add_to(again, to);
        }
    }
    for (const game::PartId part : again) {
        ticked.full_parts_after.push_back(simulation.save_column(part));
    }
}

std::vector<CharacterLook> Server::looks_for(Client& client) const {
    const game::Simulation& simulation = game_->simulation();
    std::vector<CharacterLook> looks;
    std::map<game::Entity, game::Look> told;
    for (const Sitting& each : seats_) {
        if (!each.look || !simulation.has_character(each.entity) ||
            !among(client.holds, game::get_part(simulation, each.entity))) {
            continue;
        }
        const auto before = client.looks.find(each.entity);
        if (before == client.looks.end() || before->second != *each.look) {
            looks.push_back({.character = each.entity, .look = *each.look});
        }
        told.emplace(each.entity, *each.look);
    }
    client.looks = std::move(told);
    return looks;
}

void Server::tell_tick(std::vector<TickUpdate> begun, const game::Rules& rules) {
    constexpr std::size_t kMostUnsaid = std::size_t{10} * game::kTicksPerSecond;
    const game::Simulation& simulation = game_->simulation();
    const std::uint64_t tick = simulation.get_tick();
    // Clients that hold the same parts, as those whose players are
    // together do, are told the same hash: it is worked out once.
    std::map<std::vector<game::PartId>, std::uint64_t> hashes;
    for (std::size_t which = 0; which < clients_.size(); ++which) {
        Client& client = clients_[which];
        if (!client.follows) {
            continue;
        }
        TickUpdate& ticked = begun.at(which);
        ticked.tick = tick;
        ticked.rules = rules;
        after_for(client, ticked);
        const auto hashed = hashes.find(client.holds);
        ticked.hash =
            hashed != hashes.end()
                ? hashed->second
                : hashes.emplace(client.holds, simulation.hash(client.holds)).first->second;
        ticked.ticks_early = std::nullopt;
        ticked.looks = looks_for(client);
        if (client.ahead) {
            ticked.ticks_early =
                static_cast<std::int64_t>(*client.ahead) - static_cast<std::int64_t>(tick);
        }
        if (!client.again) {
            client.link->told.emplace_back(std::move(ticked));
        } else if (client.unsaid.size() >= kMostUnsaid) {
            // Given up on, and told so, which is not lost on the way.
            client.follows = false;
            client.unsaid.clear();
            client.link->told.emplace_back(FollowStopped{});
        } else {
            tell_again(client, std::move(ticked));
        }
    }
    changes_.clear();
}

} // namespace session
