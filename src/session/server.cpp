#include "session/server.h"

#include "logging/logging.h"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <ranges>
#include <utility>
#include <variant>

namespace session {

namespace {

bool has_part(const std::vector<game::PartId>& parts, game::PartId part) {
    return std::ranges::binary_search(parts, part);
}

void insert_part(std::vector<game::PartId>& parts, game::PartId part) {
    const auto at = std::ranges::lower_bound(parts, part);
    if (at == parts.end() || *at != part) {
        parts.insert(at, part);
    }
}

const logging::Tag kLog("session");

constexpr double kAssumedRoundTrip = 0.5; // seconds

} // namespace

Server::Server(std::unique_ptr<Game> game) : game_(std::move(game)) {
    game_->set_server(*this);
    static_cast<void>(connect(true));
    changes_.clear();
}

Server::~Server() {
    try {
        receive_messages();
    } catch (const std::exception& error) {
        logging::log_error(kLog, "could not handle the last messages: {}", error.what());
    }
    game_.reset();
}

std::shared_ptr<Link> Server::connect(bool trusted) {
    Client client;
    last_client_id_.value += 1;
    client.id = last_client_id_;
    client.link = std::make_shared<Link>();
    client.trusted = trusted;
    const ClientId id = client.id;
    const std::shared_ptr<Link> link = clients_.emplace_back(std::move(client)).link;
    game_->add_client(id);
    return link;
}

void Server::disconnect(const Link& link) {
    if (clients_.empty() || clients_.front().link.get() == &link) {
        return;
    }
    const auto found = std::ranges::find_if(
        clients_, [&](const Client& each) { return each.link.get() == &link; });
    if (found == clients_.end()) {
        return;
    }
    const ClientId id = found->id;
    game_->remove_client(id);
    std::erase_if(players_, [&](const SeatedPlayer& each) { return each.client == id; });
    std::erase_if(clients_, [&](const Client& each) { return each.id == id; });
}

Server::Client* Server::find_client(ClientId client) {
    const auto found = std::ranges::find(clients_, client, &Client::id);
    return found == clients_.end() ? nullptr : &*found;
}

Server::SeatedPlayer* Server::find_player(ClientId client, Seat seat) {
    const auto found = std::ranges::find_if(players_, [&](const SeatedPlayer& each) {
        return each.client == client && each.seat == seat;
    });
    return found == players_.end() ? nullptr : &*found;
}

void Server::send(ClientId client, HostMessage message) {
    if (Client* recipient = find_client(client)) {
        recipient->link->to_client.push_back(std::move(message));
    }
}

bool Server::is_trusted(ClientId client) const {
    const auto found = std::ranges::find(clients_, client, &Client::id);
    return found != clients_.end() && found->trusted;
}

void Server::assign_seat(ClientId client, Seat seat, game::Entity entity) {
    std::erase_if(players_, [&](const SeatedPlayer& each) {
        return each.client == client && each.seat == seat;
    });
    SeatedPlayer player;
    player.client = client;
    player.seat = seat;
    player.entity = entity;
    players_.push_back(std::move(player));
    send(client, SeatAssigned{.seat = seat, .entity = entity});
}

void Server::clear_seat(ClientId client, Seat seat) {
    const std::size_t removed = std::erase_if(players_, [&](const SeatedPlayer& each) {
        return each.client == client && each.seat == seat;
    });
    if (removed > 0) {
        send(client, SeatCleared{.seat = seat});
    }
}

void Server::add_change(game::Change change, std::optional<std::vector<game::PartId>> touched) {
    changes_.push_back({
        .change = std::move(change),
        .touched_parts = std::move(touched),
        .during_tick = stepping_,
    });
}

void Server::receive_messages() {
    for (Client& client : clients_) {
        receive_from(client);
    }
}

void Server::receive_from(Client& client) {
    // Handling a message can change clients_.
    const std::shared_ptr<Link> link = client.link;
    const ClientId id = client.id;
    const bool limited = !client.trusted;
    // Some requests are slow, so only a few of a stranger's are handled in each tick.
    constexpr int kRequestsPerTick = 2;
    int requests = 0;
    std::deque<ClientMessage> waiting;
    for (; !link->to_host.empty(); link->to_host.pop_front()) {
        const ClientMessage& message = link->to_host.front();
        if (const auto* input = std::get_if<Input>(&message)) {
            if (SeatedPlayer* player = find_player(id, input->seat)) {
                receive_input(*player, *input);
            }
        } else if (std::holds_alternative<Follow>(message) ||
                   std::holds_alternative<FollowProgress>(message)) {
            if (Client* sender = find_client(id)) {
                handle_follower_message(*sender, message);
            }
        } else if (limited && requests == kRequestsPerTick) {
            waiting.push_back(message);
        } else {
            requests += 1;
            game_->handle_message(id, message);
        }
    }
    link->to_host = std::move(waiting);
}

void Server::receive_input(SeatedPlayer& player, const Input& input) const {
    constexpr double kMaxSecondsAhead = 10.0;
    constexpr std::size_t kMaxWaitingInputs = 256;
    player.names_ticks = input.tick.has_value();
    if (!input.tick) {
        player.input = input.input;
    } else if (*input.tick > player.last_input_tick &&
               *input.tick <=
                   game_->get_simulation().get_tick() + convert_to_ticks(kMaxSecondsAhead) &&
               player.upcoming_inputs.size() < kMaxWaitingInputs) {
        player.upcoming_inputs.emplace(*input.tick, input.input);
    }
}

void Server::measure_round_trip(Client& client, timing::Tick reported) const {
    constexpr std::uint32_t kFasterRepliesNeeded = 16;
    const auto newest =
        std::ranges::lower_bound(client.unconfirmed, reported, {}, [](const UnconfirmedTick& each) {
            return each.update.update->tick;
        });
    // The first report of each tick counts, because later ones took longer.
    const bool is_measured = newest != client.unconfirmed.end() &&
                             newest->update.update->tick == reported &&
                             reported > client.last_measured;
    const std::uint64_t round_trip =
        is_measured ? game_->get_simulation().get_tick() - reported : 0;
    client.last_measured = is_measured ? reported : client.last_measured;
    if (is_measured && newest->times_sent > 1) {
        // It may be a reply to any copy. Go up slowly, or a slower connection would
        // never be noticed when every tick is sent again before its reply.
        const std::uint64_t known = client.round_trip.value_or(convert_to_ticks(kAssumedRoundTrip));
        if (round_trip > known) {
            client.round_trip = known + 1;
        }
    } else if (is_measured) {
        if (!client.round_trip || round_trip > *client.round_trip) {
            client.round_trip = round_trip;
            client.faster_replies = 0;
        } else if (round_trip < *client.round_trip &&
                   ++client.faster_replies >= kFasterRepliesNeeded) {
            client.round_trip = *client.round_trip - 1;
            client.faster_replies = 0;
        }
    }
}

void Server::handle_follower_message(Client& client, const ClientMessage& message) {
    if (const auto* progress = std::get_if<FollowProgress>(&message)) {
        constexpr double kMaxSecondsPredicted = 10.0;
        const timing::Tick now = game_->get_simulation().get_tick();
        // No client that works says this.
        if (progress->predicted > now + convert_to_ticks(kMaxSecondsPredicted)) {
            return;
        }
        client.last_heard = now;
        measure_round_trip(client, progress->newest);
        while (!client.unconfirmed.empty() &&
               client.unconfirmed.front().update.update->tick <= progress->received) {
            client.unconfirmed.pop_front();
        }
        // The report is for the tick that comes next.
        client.ticks_early = static_cast<std::int64_t>(progress->predicted.value) -
                             static_cast<std::int64_t>(now.value) - 1;
    } else if (const auto* follow = std::get_if<Follow>(&message);
               follow != nullptr && !client.following) {
        client.resend = follow->resend;
        start_following(client);
    }
}

void Server::start_following(Client& client) {
    client.following = true;
    client.known_changes = changes_.size();
    client.last_heard = game_->get_simulation().get_tick();
    const std::vector<std::vector<game::PartId>> all_parts = find_held_parts();
    const auto self = std::ranges::find(clients_, client.id, &Client::id);
    const auto index = std::ranges::count_if(clients_.begin(), self,
                                             [](const Client& each) { return each.following; });
    client.held_parts = all_parts.at(static_cast<std::size_t>(index));
    const game::Simulation& simulation = game_->get_simulation();
    const std::vector<game::PartId> occupied = simulation.get_occupied_columns();
    FollowStarted started{
        .changes = game_->collect_follower_changes(client.id, client.held_parts, true),
        .tick = simulation.get_tick(),
        .held_parts = client.held_parts,
        .parts = {},
    };
    for (const game::PartId part : client.held_parts) {
        if (std::ranges::binary_search(occupied, part)) {
            started.parts.push_back(simulation.save_column(part));
        }
    }
    client.is_told = false;
    client.link->to_client.emplace_back(std::move(started));
}

void Server::run_tick() {
    receive_messages();
    game::Simulation& simulation = game_->get_simulation();
    game::Inputs inputs;
    const timing::Tick next = simulation.get_tick() + 1;
    for (SeatedPlayer& each : players_) {
        const game::Input input = take_input(each, next);
        if (simulation.has_character(each.entity)) {
            inputs[each.entity] = input;
        }
    }
    game_->add_inputs(inputs);
    const game::Rules rules = game_->get_rules();
    Updates updates = begin_updates(inputs, rules);
    stepping_ = true;
    simulation.step(inputs, rules);
    stepping_ = false;
    send_updates(std::move(updates));
    game_->finish_tick();
}

std::vector<std::vector<game::PartId>> Server::find_held_parts() const {
    // Sorted once, so that the time does not grow with clients times players.
    std::map<ClientId, std::vector<game::Entity>> characters_of;
    for (const SeatedPlayer& each : players_) {
        if (game_->get_simulation().has_character(each.entity)) {
            characters_of[each.client].push_back(each.entity);
        }
    }
    std::vector<std::vector<game::Entity>> characters_by_client;
    for (const Client& client : clients_) {
        if (!client.following) {
            continue;
        }
        const auto found = characters_of.find(client.id);
        characters_by_client.push_back(found != characters_of.end() ? std::move(found->second)
                                                                    : std::vector<game::Entity>());
    }
    return game_->find_parts_in_reach(characters_by_client);
}

TickUpdate Server::begin_update(const Group& group) const {
    const game::Simulation& simulation = game_->get_simulation();
    // Only looked up for a client with new parts, which few have in a tick.
    std::optional<std::vector<game::PartId>> occupied;
    const std::vector<game::PartId>& parts = group.parts;
    const std::vector<game::PartId>& old_parts = group.old_parts;
    TickUpdate update;
    update.dropped_parts =
        old_parts | std::views::filter([&](game::PartId part) { return !has_part(parts, part); }) |
        std::ranges::to<std::vector>();
    std::vector<game::PartId> full_parts;
    for (std::size_t index = group.known_changes; index < changes_.size(); ++index) {
        const RecordedChange& each = changes_[index];
        // It can only follow a change if it holds every part involved, and
        // none of them is replaced anyway.
        const bool can_apply =
            !each.touched_parts || std::ranges::all_of(*each.touched_parts, [&](game::PartId part) {
                return has_part(old_parts, part) && has_part(parts, part) &&
                       !has_part(full_parts, part);
            });
        if (can_apply) {
            update.changes.push_back(each.change);
            continue;
        }
        for (const game::PartId part : *each.touched_parts) {
            if (has_part(parts, part)) {
                insert_part(full_parts, part);
            }
        }
    }
    for (const game::PartId part : parts) {
        if (has_part(old_parts, part)) {
            continue;
        }
        if (!occupied) {
            occupied = simulation.get_occupied_columns();
        }
        if (has_part(*occupied, part)) {
            insert_part(full_parts, part);
        } else {
            update.empty_parts.push_back(part);
        }
    }
    for (const game::PartId part : full_parts) {
        update.full_parts.push_back(simulation.save_column(part));
    }
    return update;
}

Server::Updates Server::begin_updates(const game::Inputs& inputs, const game::Rules& rules) {
    const game::Simulation& simulation = game_->get_simulation();
    std::map<game::PartId, std::vector<game::Entity>> characters_in;
    std::map<game::Entity, ToldInput> now_told;
    for (const auto& [entity, input] : inputs) {
        if (simulation.has_character(entity)) {
            const game::PartId part = game::get_part(simulation, entity);
            characters_in[part].push_back(entity);
            now_told.emplace(entity, ToldInput{.part = part, .input = input});
        }
    }
    std::vector<std::vector<game::PartId>> held_parts = find_held_parts();
    Updates updates;
    std::size_t next_held = 0;
    for (Client& client : clients_) {
        if (!client.following) {
            continue;
        }
        Group group{
            .old_parts = std::exchange(client.held_parts, std::move(held_parts[next_held])),
            .parts = client.held_parts,
            .is_told = std::exchange(client.is_told, true),
            .known_changes = std::exchange(client.known_changes, 0),
        };
        next_held += 1;
        GroupUpdate& its = updates[std::move(group)];
        its.clients.push_back(client.id);
        std::vector<game::Change> own =
            game_->collect_follower_changes(client.id, client.held_parts, false);
        if (!own.empty()) {
            its.own_changes.emplace(client.id, std::move(own));
        }
    }
    for (auto& [group, its] : updates) {
        its.update = begin_update(group);
        if (!group.is_told || told_rules_ != rules) {
            its.update.rules = rules;
        }
        for (const game::PartId part : group.parts) {
            const auto found = characters_in.find(part);
            if (found == characters_in.end()) {
                continue;
            }
            for (const game::Entity entity : found->second) {
                const game::Input& input = inputs.at(entity);
                // One that comes back is told again, whatever the clients still have.
                const auto told = told_inputs_.find(entity);
                if (!group.is_told || told == told_inputs_.end() ||
                    !has_part(group.old_parts, told->second.part) || told->second.input != input) {
                    its.update.inputs.emplace(entity, input);
                }
            }
        }
    }
    told_inputs_ = std::move(now_told);
    told_rules_ = rules;
    changes_.clear();
    return updates;
}

std::uint64_t Server::convert_to_ticks(double seconds) const {
    return game_->get_simulation().get_tick_rate().convert_to_ticks(seconds);
}

game::Input Server::take_input(SeatedPlayer& player, timing::Tick tick) {
    if (!player.names_ticks) {
        return std::exchange(player.input, {});
    }
    bool found = false;
    game::Input input;
    // Includes inputs that came too late for their own tick.
    while (!player.upcoming_inputs.empty() && player.upcoming_inputs.begin()->first <= tick) {
        const game::Input each = player.upcoming_inputs.begin()->second;
        input = found ? game::merge_inputs(input, each) : each;
        found = true;
        player.last_input_tick = player.upcoming_inputs.begin()->first;
        player.upcoming_inputs.erase(player.upcoming_inputs.begin());
    }
    if (found) {
        player.last_input = game::predict_input(input);
        return input;
    }
    // A client only sends changes, but it reports while it is there.
    constexpr double kMaxSecondsRepeated = 0.5;
    const Client* client = find_client(player.client);
    if (client != nullptr && tick <= client->last_heard + convert_to_ticks(kMaxSecondsRepeated)) {
        return player.last_input;
    }
    return {};
}

void Server::send_with_resends(Client& client, const SharedUpdate& update) const {
    constexpr double kSpareSeconds = 2.0 / 60.0;
    constexpr std::size_t kMaxResends = 40;
    const timing::Tick now = update.update->tick;
    // The first tick of a packet waits for the others before it leaves.
    const std::uint64_t ticks_per_packet =
        std::max<std::uint64_t>(convert_to_ticks(1.0 / game_->get_send_rate()), 1);
    const std::uint64_t timeout = client.round_trip.value_or(convert_to_ticks(kAssumedRoundTrip)) +
                                  std::max<std::uint64_t>(convert_to_ticks(kSpareSeconds), 1) +
                                  ticks_per_packet - 1;
    // A silent client gets only its oldest tick, so that a broken connection
    // is not flooded.
    const std::size_t limit = now - client.last_heard > 2 * timeout ? 1 : kMaxResends;
    std::vector<UnconfirmedTick*> overdue;
    for (UnconfirmedTick& each : client.unconfirmed) {
        if (overdue.size() >= limit) {
            break;
        }
        if (now - each.sent_at > timeout) {
            overdue.push_back(&each);
        }
    }
    // A link with too much to carry drops what was queued first, and a client
    // can only use its oldest missing tick. So the newest go first.
    client.link->to_client.emplace_back(update);
    for (UnconfirmedTick* each : overdue | std::views::reverse) {
        client.link->to_client.emplace_back(each->update);
        each->sent_at = now;
        each->times_sent += 1;
    }
    client.unconfirmed.push_back({.update = update, .sent_at = now, .times_sent = 1});
}

void Server::finish_update(const std::vector<game::PartId>& parts, TickUpdate& update) const {
    const game::Simulation& simulation = game_->get_simulation();
    for (const RecordedChange& each : changes_) {
        if (!each.touched_parts || std::ranges::all_of(*each.touched_parts, [&](game::PartId part) {
                return has_part(parts, part);
            })) {
            update.start_changes.push_back(each.change);
        }
    }
    std::vector<game::PartId> full_parts;
    for (const auto& [from, to] : simulation.get_crossings()) {
        if (has_part(parts, to) && !has_part(parts, from)) {
            insert_part(full_parts, to);
        }
    }
    for (const game::PartId part : full_parts) {
        update.full_parts_after.push_back(simulation.save_column(part));
    }
}

void Server::send_updates(Updates updates) {
    const game::Simulation& simulation = game_->get_simulation();
    std::map<std::vector<game::PartId>, std::uint32_t> hashes;
    std::map<ClientId, SharedUpdate> update_of;
    for (auto& [group, its] : updates) {
        its.update.tick = simulation.get_tick();
        finish_update(group.parts, its.update);
        const auto [known, is_new] = hashes.try_emplace(group.parts);
        if (is_new) {
            known->second = convert_hash(simulation.hash(group.parts));
        }
        its.update.hash = known->second;
        for (auto& [client, own] : its.own_changes) {
            auto copy = std::make_shared<TickUpdate>(its.update);
            copy->changes.append_range(std::views::as_rvalue(own));
            update_of[client].update = std::move(copy);
        }
        const SharedUpdate shared{
            .update = std::make_shared<const TickUpdate>(std::move(its.update)),
            .wire = std::make_shared<std::string>(),
        };
        for (const ClientId client : its.clients) {
            update_of.try_emplace(client, shared);
        }
    }
    for (Client& client : clients_) {
        if (client.following) {
            send_update(client, update_of.at(client.id));
        }
    }
    changes_.clear();
}

void Server::send_update(Client& client, const SharedUpdate& update) const {
    constexpr double kMaxSecondsUnconfirmed = 10.0;
    if (!client.resend) {
        client.link->to_client.emplace_back(update);
        return;
    }
    if (client.unconfirmed.size() >= convert_to_ticks(kMaxSecondsUnconfirmed)) {
        client.following = false;
        client.unconfirmed.clear();
        client.link->to_client.emplace_back(FollowStopped{});
        return;
    }
    if (const auto ticks = std::exchange(client.ticks_early, std::nullopt)) {
        client.link->to_client.emplace_back(Lead{.ticks = *ticks});
    }
    send_with_resends(client, update);
}

} // namespace session
