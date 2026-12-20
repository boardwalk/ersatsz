#include "game/host.h"

#include "game/locks.h"
#include "logging/logging.h"
#include "record/cbor.h"
#include "record/fields.h"
#include "record/value.h"
#include "sim/kept.h"
#include "world/kept.h"
#include "world/map.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <format>
#include <iterator>
#include <map>
#include <random>
#include <set>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>

namespace game {

namespace {

const logging::Tag kLog("game");

// The keys the world is kept under, in its store. A number in a key is
// written with ten digits, so that keys are in the order of their numbers.
//
//   world/format     which way of keeping the world this is: kFormat
//   world/realm      the world's own number, for its accounts' passwords,
//                    which are worked with it and with the host's key
//   account/NAME     an account: account::Account
//   world/things     what the simulation keeps of things beside the things
//                    themselves, with every column at rest: the ids not
//                    yet given, and what the world has said that is not
//                    heard yet: sim::ThingsKept (sim::at_rest)
//   column/E/S       what is over the column of sectors E east and S
//                    south, if anything is: sim::Rested, read when the
//                    column wakes (game/shelf.h)
//   site/N           site N as it was placed: world::Placement
//   player/N         player N: world::Player
//   holding/N        what player N's character holds, all the way down:
//                    a list of sim::Thing, read when that player comes in
//
// The way of keeping the world. It goes up when what is kept can no longer
// be read as it is, and then a world kept the old way is left where it is
// and a new one begun; adding a field to what is kept does not need that
// (see record/fields.h).
constexpr std::uint64_t kFormat = 7;
constexpr const char* kWorldFolder = "world";
constexpr std::string_view kFormatKey = "world/format";
constexpr std::string_view kThingsKey = "world/things";
constexpr std::string_view kSites = "site/";
constexpr std::string_view kPlayers = "player/";
constexpr std::string_view kHolding = "holding/";

// The highest number a character has, which is its id in the simulation,
// where the ids after are things': ten digits hold it. And the most
// players one client has.
constexpr std::uint64_t kMostNumber = sim::IdAllocator::kFirst - 1;
constexpr std::size_t kMostSeats = 8;

// Whether a place is somewhere in the world: all of it a number, within a
// sector or so of the sector it is measured from, and that within the
// world. What comes from another machine is not taken on trust.
bool somewhere(const world::Position& at) {
    constexpr float kFurthest = 2.0F * static_cast<float>(world::kSectorCells) * world::kCellSize;
    constexpr std::int32_t kHalf = world::kWorldSectors / 2;
    const auto near = [](float part) { return std::isfinite(part) && std::abs(part) <= kFurthest; };
    const auto within = [](std::int32_t part) { return part >= -kHalf && part <= kHalf; };
    return near(at.offset.x) && near(at.offset.y) && near(at.offset.z) && within(at.sector.x) &&
           within(at.sector.y) && within(at.sector.z);
}

std::string numbered(std::string_view kind, std::uint64_t number) {
    return std::format("{}{:010}", kind, number);
}

template <typename T> std::string record_of(const T& thing) {
    return record::cbor_of(record::value_of(thing));
}

// Makes a thing what a record kept in the store says it is. False if it is
// not such a record.
template <typename T> bool read_record(std::string_view bytes, T& thing) {
    const std::optional<record::Value> value = record::value_of_cbor(bytes);
    return value && record::read(*value, thing);
}

// Opens the store a world is kept in, in the folder called world of the
// folder things are kept in. One kept another way than this is moved aside,
// and a new one begun. Nothing, and says why, if it cannot be opened.
std::unique_ptr<store::Store> open_store(const std::filesystem::path& keep) {
    const std::filesystem::path folder = keep / kWorldFolder;
    std::string why;
    std::unique_ptr<store::Store> store = store::Store::open(folder, &why);
    std::uint64_t format = kFormat;
    if (store) {
        bool empty = true;
        store->scan("", [&](std::string_view, std::string_view) {
            empty = false;
            return false;
        });
        const std::optional<std::string> kept = store->get(kFormatKey);
        if (!empty && !(kept && read_record(*kept, format))) {
            format = 0;
        }
    }
    if (store && format != kFormat) {
        store.reset();
        const std::filesystem::path aside = keep / std::format("world-format-{}", format);
        std::error_code error;
        std::filesystem::remove_all(aside, error);
        std::filesystem::rename(folder, aside, error);
        logging::warn(kLog,
                      "the world in {} is kept another way than this program keeps one, and has "
                      "been moved to {}; a new world is begun",
                      folder.string(), aside.string());
        store = error ? nullptr : store::Store::open(folder, &why);
    }
    if (!store) {
        logging::error(kLog, "the world kept in {} cannot be opened: {}", folder.string(), why);
    }
    return store;
}

// Reads what has been placed in the world, and its things, from where it is
// kept, if anything has been. False, and says why, if it cannot be read.
bool read_world(WorldState& state) {
    bool good = true;
    state.store->scan(kSites, [&](std::string_view key, std::string_view bytes) {
        world::Placement placement;
        // The sites have to come as they were placed, none missing.
        good = read_record(bytes, placement) &&
               key == numbered(kSites, state.places->sites().size() + 1);
        try {
            if (good) {
                state.places->add(placement);
            }
        } catch (const std::exception&) {
            // A site its dungeon cannot be made in, as a newer rule has it.
            good = false;
        }
        return good;
    });
    if (const std::optional<std::string> bytes = state.store->get(kThingsKey)) {
        good = good && read_record(*bytes, state.things.emplace());
    }
    // The world's own number: made now, if this is the world's beginning.
    const std::optional<std::string> realm = state.store->get(account::kRealmKey);
    record::Bytes kept_realm;
    const std::optional<account::Realm> read =
        realm && read_record(*realm, kept_realm) ? account::realm_of(kept_realm) : std::nullopt;
    if (read) {
        state.realm = *read;
    } else {
        state.realm = account::new_realm();
        store::Batch batch;
        batch.put(std::string(account::kRealmKey), record_of(account::bytes_of(state.realm)));
        state.store->write(std::move(batch));
    }
    if (!good) {
        logging::error(kLog, "what is kept of the world cannot be read");
    }
    state.kept_sites = state.places->sites().size();
    state.opened_sites = state.kept_sites;
    return good;
}

// The player kept as `number`, if there is one. False, and says why, if
// they cannot be read.
bool read_player(const WorldState& state, std::uint64_t number,
                 std::optional<world::Player>& kept) {
    const std::optional<std::string> bytes = state.store->get(numbered(kPlayers, number));
    if (!bytes) {
        return true;
    }
    world::Player player;
    if (!read_record(*bytes, player) || !world::sound(player) ||
        std::ranges::any_of(player.sites, [&](std::uint32_t site) {
            return site > state.places->sites().size();
        })) {
        logging::error(kLog, "what is kept of player {} cannot be read", number);
        return false;
    }
    kept = std::move(player);
    return true;
}

// What the character of the player kept as `number` holds, if anything is
// kept of that. False, and says why, if it cannot be read.
bool read_holding(const WorldState& state, std::uint64_t number, std::vector<sim::Thing>& holding) {
    const std::optional<std::string> bytes = state.store->get(numbered(kHolding, number));
    if (bytes && !read_record(*bytes, holding)) {
        logging::error(kLog, "what is kept of what player {} holds cannot be read", number);
        return false;
    }
    return true;
}

// The trails of every other player that is kept: those that can be read.
std::vector<world::Trail> others_trails(store::Store& store, std::uint64_t number) {
    std::vector<world::Trail> trails;
    store.scan(kPlayers, [&](std::string_view key, std::string_view bytes) {
        world::Player other;
        if (key != numbered(kPlayers, number) && read_record(bytes, other)) {
            trails.push_back(std::move(other.trail));
        }
        return true;
    });
    return trails;
}

// How many places a new player is tried at before there is given up on
// them, when nobody said where they come in.
constexpr int kStartTries = 8;

// Where a new player comes into the world, when nobody says where: the
// first at the usual start of the world scene, and every other somewhere
// dry chosen by chance from their number, anywhere in the world; and at
// each try after the first, somewhere else.
world::Cell new_start(const world::MapLand& map, std::uint64_t number, int attempt) {
    if (number == 1 && attempt == 0) {
        return kWorldStart;
    }
    std::mt19937_64 chance(world::scrambled((number << 8U) + static_cast<std::uint64_t>(attempt)));
    constexpr std::int32_t kHalfWorld = (world::kWorldSectors / 2) * world::kSectorCells;
    std::uniform_int_distribution<std::int32_t> anywhere(-kHalfWorld, kHalfWorld - 1);
    // Land that stands this far out of the sea, in steps: ten metres.
    constexpr std::int32_t kDry = 10 * world::kStepsPerMetre;
    world::Cell cell(anywhere(chance), 0, anywhere(chance));
    for (int tries = 0; tries < 200 && map.height(cell.x, cell.z, 1024) < kDry; ++tries) {
        cell = world::Cell(anywhere(chance), 0, anywhere(chance));
    }
    return cell;
}

} // namespace

std::optional<Opened> open_world(const world::MapLand& map, const WorldSetup& setup) {
    WorldState state;
    state.places = std::make_unique<world::Places>();
    state.start = setup.start;
    if (setup.keep) {
        state.store = open_store(*setup.keep);
        if (!state.store || !read_world(state)) {
            return std::nullopt;
        }
    }
    world::Dungeon level = world::mapped_land(map, setup.start.value_or(kWorldStart), kLandReach,
                                              setup.block, setup.levels);
    if (!level.land) {
        return std::nullopt;
    }
    return Opened{.state = std::move(state), .level = std::move(level)};
}

Host::Host(world::Dungeon level, std::optional<WorldState> world,
           std::shared_ptr<const world::MapLand> map, bool bot, Recipe made_from)
    : map_(std::move(map)), level_(std::move(level)), made_from_(std::move(made_from)),
      world_(std::move(world)), bot_(bot) {
    hole_new_sites();
    // The ground of a land is made where a character is, chunk by chunk.
    const sim::Ground ground = level_.land && level_.land->levels >= 2
                                   ? game::land_ground_of(*level_.land)
                                   : sim::Ground();
    simulation_ = std::make_unique<sim::Simulation>(
        level_.pieces, ground, level_.portals,
        world_ ? game::placed_near(*world_->places) : sim::Nearby(), game::kinds());
    // What is over a column no character is near is kept aside, and those
    // that follow are told what a column wakes with.
    shelf_ = std::make_unique<Shelf>(
        world_ && world_->store ? world_->store.get() : nullptr, [this](const sim::Rested& woke) {
            did(Woke{.column = woke.column, .carrying = woke.carrying, .things = woke.things},
                std::vector{woke.column});
        });
    simulation_->kept_by(*shelf_);
    // And of the ids each column is handed, which only the host hands
    // out.
    simulation_->granting([this](world::Sector column, sim::IdRange range) {
        did(Granted{.column = column, .range = range}, std::vector{column});
    });
    // The things of a world that was kept are as they were left. A level's
    // own locks are told of once, as it begins.
    if (world_) {
        if (const std::optional<sim::ThingsKept> kept = std::exchange(world_->things, {})) {
            simulation_->carry(*kept);
        }
    }
    for (const world::Lock& lock : level_.locks) {
        hear(key_lies(lock));
        hear(door_shut(lock));
    }
}

void Host::run_by(session::Server& server) {
    server_ = &server;
}

// A client that comes is told the level as it was before anything was
// placed in it, whether the host keeps accounts, and then each site there
// is.
void Host::came(session::ClientId client) {
    World told{.made_from = made_from_, .level = level_};
    if (told.level.land) {
        told.level.land->holes.clear();
    }
    server_->tell(client, std::move(told));
    server_->tell(client, Accounts{
                              .kept = keeps_accounts(),
                              .realm = world_ ? world_->realm : account::Realm(),
                          });
    for (std::size_t site = 0; site < holed_; ++site) {
        server_->tell(client, Placed{.site = sites().at(site)});
    }
}

// Each of a client's players leaves, kept as one who leaves is.
void Host::went(session::ClientId client) {
    const auto theirs = [&](const std::unique_ptr<Playing>& each) {
        return each->client == client;
    };
    // Each leaving takes one out of the players.
    for (auto next = std::ranges::find_if(playing_, theirs); next != playing_.end();
         next = std::ranges::find_if(playing_, theirs)) {
        leave(client, (*next)->seat);
    }
    known_.erase(client);
}

// The sites that are in the world, for one that follows to put in its own
// before anything else.
std::vector<Change> Host::before() const {
    std::vector<Change> changes;
    for (std::size_t site = 0; site < holed_; ++site) {
        const world::PlacedSite& placed = sites().at(site);
        changes.emplace_back(Sited{.number = placed.number, .placement = placed.placement});
    }
    return changes;
}

// Where a bot plays for a player, it asks what the player would.
void Host::asks(Inputs& inputs) {
    for (const std::unique_ptr<Playing>& playing : playing_) {
        if (playing->walker && !playing->lifted) {
            inputs[playing->character] = playing->walker->input(*simulation_, playing->character);
        }
    }
}

// Characters are solid to each other.
Rules Host::rules() const {
    return {.characters_collide = true};
}

// After a tick. In the world scene, a second at a time, where each
// character is goes on its player's trail; when it goes into the dungeon it
// was to go into, or comes out of the way out of one, the next site is
// looked for, aside while the world goes on, and the world is kept; and
// once one has been found, it is placed, and the clients told.
void Host::ticked() {
    for (const std::unique_ptr<Playing>& playing : playing_) {
        // One that is out of the world goes nowhere in it.
        if (!playing->lifted) {
            if (simulation_->portals(playing->character) != playing->portals) {
                playing->portals = simulation_->portals(playing->character);
                came_through_portal(*playing);
            }
            follow(*playing);
        }
        place_what_was_found(*playing);
        look_for_next(*playing);
        tell_going(*playing);
    }
    std::erase_if(abandoned_, [](const auto& search) { return search.ready(); });
}

// Something done to the simulation between ticks is put down for those
// that follow to be told: not as this is made, with no server yet.
void Host::did(Change change, std::optional<std::vector<Where>> touched) {
    if (server_ != nullptr) {
        server_->did(std::move(change), std::move(touched));
    }
}

namespace {

// The column of sectors a place is over.
Where column_over(const world::Position& place) {
    const world::Sector sector = world::normalized(place).sector;
    return {sector.x, 0, sector.z};
}

} // namespace

Where Host::over(sim::CharacterId character) const {
    return column_over(simulation_->character(character).feet);
}

namespace {

// The columns that are awake, in groups: every one that is beside one of a
// group is of it. Which group each column is in, and the columns of each.
struct Groups {
    std::map<Where, std::size_t> of;
    std::vector<std::vector<Where>> columns;
};

Groups groups_of(const std::vector<Where>& awake) {
    Groups groups;
    const auto join = [&](Where beside, std::vector<Where>& group) {
        if (std::ranges::binary_search(awake, beside) &&
            groups.of.emplace(beside, groups.columns.size() - 1).second) {
            group.push_back(beside);
        }
    };
    for (const Where first : awake) {
        if (groups.of.contains(first)) {
            continue;
        }
        std::vector<Where>& group = groups.columns.emplace_back();
        join(first, group);
        for (std::size_t next = 0; next < group.size(); ++next) {
            const Where from = group[next];
            for (std::int32_t south = -1; south <= 1; ++south) {
                for (std::int32_t east = -1; east <= 1; ++east) {
                    join({from.x + east, 0, from.z + south}, group);
                }
            }
        }
    }
    return groups;
}

} // namespace

// The groups at the far side of the portals near a column: those whose
// doorway is over it or a column beside it.
void Host::through(Where column, const std::map<Where, std::size_t>& group_of,
                   std::set<std::size_t>& groups) const {
    const auto leads = [&](const world::Portal& portal) {
        const Where at = column_over(portal.at);
        const auto far = group_of.find(column_over(portal.to));
        if (std::abs(at.x - column.x) <= 1 && std::abs(at.z - column.z) <= 1 &&
            far != group_of.end()) {
            groups.insert(far->second);
        }
    };
    std::ranges::for_each(level_.portals, leads);
    for (const world::PlacedSite& site : sites()) {
        std::ranges::for_each(site.dungeon.portals, leads);
    }
}

// The columns that will be awake fall into groups, each joined to the
// next, and nothing in one has to do with another within a tick
// (sim/things.h). Whoever plays a character holds the group it is in; and
// the group at the far side of any portal near it, so that what goes on
// there is seen through the doorway, and going through finds it there.
std::vector<std::vector<Where>> Host::parts(const std::vector<std::vector<Entity>>& players) const {
    const Groups groups = groups_of(simulation_->waking());
    std::vector<std::vector<Where>> held;
    for (const std::vector<Entity>& each : players) {
        std::set<std::size_t> theirs;
        for (const Entity character : each) {
            if (!simulation_->has(character)) {
                continue;
            }
            const Where column = over(character);
            if (const auto group = groups.of.find(column); group != groups.of.end()) {
                theirs.insert(group->second);
            }
            through(column, groups.of, theirs);
        }
        std::vector<Where>& parts = held.emplace_back();
        for (const std::size_t group : theirs) {
            std::ranges::copy(groups.columns[group], std::back_inserter(parts));
        }
        std::ranges::sort(parts);
    }
    return held;
}

std::optional<account::Account> Host::kept_account(std::string_view name) const {
    if (!world_ || !world_->store) {
        return std::nullopt;
    }
    account::Account account;
    const std::optional<std::string> kept = world_->store->get(account::key_of(name));
    return kept && read_record(*kept, account) ? std::optional(std::move(account)) : std::nullopt;
}

// What is kept of an account is read each time it is wanted: two seats may
// be the same account's, and each adds to its characters.
std::optional<account::Account> Host::account_of(session::ClientId client, Seat seat) const {
    const auto known = known_.find(client);
    if (known == known_.end()) {
        return std::nullopt;
    }
    const auto said = known->second.accounts.find(seat);
    return said == known->second.accounts.end() ? std::nullopt : kept_account(said->second);
}

bool Host::may(session::ClientId client, Seat seat, std::string_view flag) const {
    if (!keeps_accounts() || server_->trusted(client)) {
        return true;
    }
    const std::optional<account::Account> account = account_of(client, seat);
    return account && account->has(flag);
}

// A seat says who its player is. A name the host has not heard is a new
// account, whose password is the one this proof is of; one whose password
// was taken away, with the store tool, has this one from now on. A seat
// that had said who it was is the new account's and not the old one's.
//
// Guessing at an account is slow, whoever guesses and over however many
// connections: after a second wrong proof for it, none is looked at for a
// second, and after each wrong one more for twice as long, up to a minute,
// until it is given the right one. Whoever runs the host does not wait.
void Host::login(session::ClientId client, const Login& login) {
    constexpr int kMostDenied = 5;
    constexpr std::uint64_t kFirstWait = kTicksPerSecond;
    constexpr std::uint64_t kLongestWait = std::uint64_t{60} * kTicksPerSecond;
    Known& known = known_[client];
    const auto denied = [&] {
        // Whoever runs the host may try as often as they like.
        known.denied += server_->trusted(client) ? 0 : 1;
        server_->tell(client, Denied{.seat = login.seat});
    };
    // Whoever is playing in a seat stays who they are.
    if (in_seat(client, login.seat) != nullptr) {
        denied();
        return;
    }
    known.accounts.erase(login.seat);
    const std::optional<std::string> name = account::name_of(login.name);
    if (!keeps_accounts() || !name || known.denied >= kMostDenied ||
        known.accounts.size() >= kMostSeats) {
        denied();
        return;
    }
    account::Account account = kept_account(*name).value_or(account::Account());
    account::Kept known_by{};
    if (account.kept.bytes.size() == known_by.size()) {
        const bool waits = !server_->trusted(client);
        const std::uint64_t now = simulation_->tick();
        if (const auto slowed = slowed_.find(*name);
            waits && slowed != slowed_.end() && now < slowed->second.until) {
            server_->tell(client, Denied{.seat = login.seat, .wait = true});
            return;
        }
        std::ranges::copy(account.kept.bytes, known_by.begin());
        if (!account::proves(login.proof, known_by)) {
            if (waits) {
                Slowed& slowed = slowed_[*name];
                slowed.wrong += 1;
                if (slowed.wrong >= 2) {
                    const std::uint64_t doubled = std::min<std::uint64_t>(slowed.wrong - 2, 6);
                    slowed.until = now + std::min(kFirstWait << doubled, kLongestWait);
                }
            }
            denied();
            return;
        }
        slowed_.erase(*name);
    } else {
        const account::Kept made = account::kept_of(login.proof);
        account.name = *name;
        account.kept.bytes.assign(made.begin(), made.end());
        keep_account(account);
    }
    server_->tell(client, LoggedIn{
                              .seat = login.seat,
                              .name = account.name,
                              .flags = account.flags,
                          });
    known.accounts[login.seat] = account.name;
}

void Host::keep_account(const account::Account& account) {
    if (!world_ || !world_->store) {
        return;
    }
    store::Batch batch;
    batch.put(account::key_of(account.name), record_of(account));
    world_->store->write(std::move(batch));
}

// The number a new character has: the one after the highest there is, kept
// or playing, whether or not what is kept of it can be read.
std::uint64_t Host::new_number(const std::vector<Character>& all) const {
    std::uint64_t highest = all.empty() ? 0 : all.back().number;
    if (world_ && world_->store) {
        world_->store->scan(kPlayers, [&](std::string_view key, std::string_view) {
            std::uint64_t kept = 0;
            const std::string_view digits = key.substr(kPlayers.size());
            std::from_chars(digits.data(), digits.data() + digits.size(), kept);
            highest = std::max(highest, kept);
            return true;
        });
    }
    return highest + 1;
}

// On a host that keeps accounts, a seat that has said who it is plays one
// of its account's characters, or a new one with a name that is a name and
// is no other character's, which becomes the account's; one that has yet to
// say who it is, nobody. On a host that keeps none, every character is new.
std::optional<std::string> Host::why_not(session::ClientId client, const Join& asked,
                                         const std::vector<Character>& all,
                                         std::string& name) const {
    if (!keeps_accounts()) {
        return asked.character ? std::optional(std::string()) : std::nullopt;
    }
    const std::optional<account::Account> account = account_of(client, asked.seat);
    if (!account) {
        return std::string();
    }
    if (asked.character) {
        const bool theirs =
            std::ranges::find(account->characters, *asked.character) != account->characters.end();
        return theirs ? std::nullopt : std::optional(std::string());
    }
    const std::optional<std::string> written = account::character_name_of(asked.name);
    if (!written) {
        return std::string(Refused::kNoName);
    }
    if (std::ranges::any_of(
            all, [&](const Character& each) { return account::same_name(each.name, *written); })) {
        return std::string(Refused::kNameTaken);
    }
    name = *written;
    return std::nullopt;
}

void Host::add_character(sim::CharacterId id, const world::Position& spawn,
                         std::vector<sim::Thing> holding) {
    did(Added{.character = id, .spawn = spawn, .holding = holding},
        std::vector{column_over(spawn)});
    simulation_->add(id, spawn, std::move(holding));
}

std::vector<sim::Thing> Host::remove_character(sim::CharacterId id) {
    did(Removed{.character = id}, std::vector{over(id)});
    return simulation_->remove(id);
}

void Host::mode_character(sim::CharacterId id, std::uint8_t modes) {
    did(Moded{.character = id, .modes = modes}, std::vector{over(id)});
    simulation_->mode(id, modes);
}

void Host::hear(Heard heard) {
    simulation_->tell(heard.at, heard.what, heard.with);
    std::vector<Where> touched{column_over(heard.at)};
    did(std::move(heard), std::move(touched));
}

void Host::put_baddie(const world::Position& near) {
    if (!level_.land) {
        return;
    }
    const world::Cell beside = world::cell_of(world::moved(near, {6.0F, 0.0F, 4.0F}));
    const std::int32_t ground =
        world::land_top(*level_.land, world::position_of({beside.x, 0, beside.z}));
    const world::Position at = world::position_of(
        {beside.x, world::floor_divide(ground, world::kStepsPerCell) + 1, beside.z});
    hear(Heard{.at = at, .what = "baddie", .with = {{"at", at}}});
}

Host::~Host() {
    try {
        keep();
        // What could not be written is given once more.
        if (world_ && world_->store && !world_->store->flush()) {
            keep();
        }
    } catch (const std::exception& error) {
        logging::error(kLog, "could not keep the world: {}", error.what());
    }
}

Host::Playing* Host::in_seat(session::ClientId client, Seat seat) {
    const auto found = std::ranges::find_if(
        playing_, [&](const auto& each) { return each->client == client && each->seat == seat; });
    return found == playing_.end() ? nullptr : found->get();
}

world::Position Host::feet(const Playing& playing) const {
    return playing.lifted ? playing.player.feet.value_or(playing.player.start)
                          : simulation_->character(playing.character).feet;
}

void Host::lift(Playing& playing) {
    if (playing.lifted) {
        return;
    }
    playing.player.feet = feet(playing);
    playing.holding = remove_character(playing.character);
    playing.lifted = true;
}

// The characters that are kept, and those being played that are not kept
// yet, lowest number first.
std::vector<Character> Host::characters() const {
    std::vector<Character> all;
    if (world_ && world_->store) {
        world_->store->scan(kPlayers, [&](std::string_view, std::string_view bytes) {
            world::Player kept;
            if (read_record(bytes, kept)) {
                all.push_back({
                    .number = kept.number,
                    .name = kept.name,
                    .done = kept.done,
                    .played = kept.trail.played,
                    .playing = false,
                });
            }
            return true;
        });
    }
    for (const std::unique_ptr<Playing>& playing : playing_) {
        const world::Player& player = playing->player;
        auto found = std::ranges::find(all, player.number, &Character::number);
        if (found == all.end()) {
            found = all.insert(all.end(), Character());
            found->number = player.number;
        }
        found->name = player.name;
        found->done = player.done;
        found->played = player.trail.played;
        found->playing = true;
    }
    std::ranges::sort(all, {}, &Character::number);
    return all;
}

std::vector<Character> Host::characters(const account::Account& account) const {
    std::vector<Character> theirs = characters();
    std::erase_if(theirs, [&](const Character& each) {
        return std::ranges::find(account.characters, each.number) == account.characters.end();
    });
    return theirs;
}

// What a client asks for its players. False if this is not that.
// What a client asks that is the game's own to answer.
void Host::asked(session::ClientId client, const session::Asked& asked) {
    if (const List* list = std::get_if<List>(&asked)) {
        // Those of the seat's account; of a seat that has said none, none.
        const std::optional<account::Account> account = account_of(client, list->seat);
        server_->tell(client,
                      Characters{
                          .seat = list->seat,
                          .characters = account ? characters(*account) : std::vector<Character>(),
                      });
    } else if (const Login* who = std::get_if<Login>(&asked)) {
        login(client, *who);
    } else if (const Join* join_as = std::get_if<Join>(&asked)) {
        join(client, *join_as);
    } else if (const Leave* leaving = std::get_if<Leave>(&asked)) {
        leave(client, leaving->seat);
    } else if (const Mode* mode = std::get_if<Mode>(&asked)) {
        // A mode is for whoever runs the host, and those it lets.
        if (Playing* playing = in_seat(client, mode->seat);
            playing != nullptr && simulation_->has(playing->character) &&
            may(client, mode->seat, account::kAdmin)) {
            const unsigned now = simulation_->character(playing->character).modes;
            const unsigned which = mode->mode & unsigned{sim::kFlying};
            mode_character(playing->character,
                           static_cast<std::uint8_t>(mode->on ? now | which : now & ~which));
        }
    } else if (const Place* place = std::get_if<Place>(&asked)) {
        // Somewhere that is nowhere is not asked for by anything of ours.
        if (Playing* playing = in_seat(client, place->seat);
            playing != nullptr && somewhere(place->feet) &&
            may(client, place->seat, account::kAdmin)) {
            start_again(*playing, place->feet);
        }
    }
}

void Host::join(session::ClientId client, const Join& asked) {
    const std::vector<Character> all = characters();
    const auto there = [&](std::uint64_t number) {
        return std::ranges::find(all, number, &Character::number);
    };
    // A number is one that can be kept under: ten digits at the most. And
    // a client has only so many players.
    const std::uint64_t number = asked.character.value_or(new_number(all));
    const auto seats = static_cast<std::size_t>(
        std::ranges::count_if(playing_, [&](const auto& each) { return each->client == client; }));
    std::string name;
    std::optional<std::string> why = why_not(client, asked, all, name);
    if (number == 0 || number > kMostNumber || seats >= kMostSeats) {
        why = std::string();
    }
    const bool taken = there(number) != all.end() && there(number)->playing;
    if (!why && taken) {
        why = std::string(Refused::kPlaying);
    }
    // One that is kept and cannot be read is not played: a new character
    // in its place would be kept over it.
    std::optional<world::Player> kept;
    std::vector<sim::Thing> holding;
    const bool readable =
        why || !world_ || !world_->store ||
        (read_player(*world_, number, kept) && read_holding(*world_, number, holding));
    if (!why && (in_seat(client, asked.seat) != nullptr || !readable)) {
        why = std::string();
    }
    if (why) {
        server_->tell(client, Refused{.seat = asked.seat, .why = *why});
        return;
    }
    auto playing = std::make_unique<Playing>();
    playing->client = client;
    playing->seat = asked.seat;
    // A character's number is its id in the simulation, for as long as
    // there is that character: what it holds is its own by that.
    playing->character = number;
    playing->player.number = number;
    playing->player.name = name;
    playing->holding = std::move(holding);
    Playing& joined = *playing_.emplace_back(std::move(playing));
    if (kept) {
        joined.player = std::move(*kept);
    }
    world::Player& player = joined.player;
    if (!world_) {
        // At the start, or as little east of it as is clear of the others.
        constexpr float kApart = 1.2F;
        constexpr int kFurthest = 64;
        player.start = level_.start;
        player.feet = level_.start;
        for (int east = 1; east < kFurthest && !clear_of_others(joined, *player.feet); ++east) {
            player.feet =
                world::moved(level_.start, {kApart * static_cast<float>(east), 0.0F, 0.0F});
        }
    } else if (kept) {
        joined.journey = journey_of(player);
    } else {
        begin(joined);
        put_baddie(player.start);
    }
    const world::Position at = player.feet.value_or(player.start);
    add_character(joined.character, at, std::exchange(joined.holding, {}));
    const std::vector<world::Position>& circuit =
        joined.journey ? joined.journey->circuit() : level_.circuit;
    if (bot_ && !circuit.empty()) {
        joined.walker.emplace(circuit);
    }
    server_->seat(client, joined.seat, joined.character);
    server_->tell(client, Welcome{
                              .seat = joined.seat,
                              .number = number,
                              .name = player.name,
                              .character = joined.character,
                              .start = player.start,
                              .feet = at,
                          });
    // A new character is the account's from now on.
    if (std::optional<account::Account> account = account_of(client, asked.seat);
        account && !asked.character) {
        account->characters.push_back(number);
        keep_account(*account);
    }
    hole_new_sites();
    tell_going(joined);
    look_for_next(joined);
    keep();
}

// A player's way through the world, on its land, kept clear of where the
// other characters that are kept have been. None outside a world.
std::unique_ptr<world::Journey> Host::journey_of(world::Player& player) {
    if (!world_ || !level_.land) {
        return nullptr;
    }
    return std::make_unique<world::Journey>(
        *level_.land, *world_->places, player,
        world_->store ? others_trails(*world_->store, player.number) : std::vector<world::Trail>());
}

void Host::begin(Playing& playing) {
    if (!world_ || !level_.land) {
        return;
    }
    const std::optional<world::Cell> asked = world_->start;
    world::Player& player = playing.player;
    const std::uint64_t number = player.number;
    if (playing_.size() > 1) {
        // Beside whoever has been in longest and is on the ground: to their
        // right, or their left, or behind them, and further off if someone
        // is already there. Its way is looked for as the world goes on.
        const auto standing = std::ranges::find_if(
            playing_, [&](const auto& each) { return each.get() != &playing && !each->lifted; });
        sim::CharacterView first;
        if (standing != playing_.end()) {
            first = simulation_->character((*standing)->character);
        } else {
            // All the others are flying: where the first of them took off.
            first.feet = feet(*playing_.front());
            first.facing = {0.0F, 0.0F, 1.0F};
        }
        const world::Vec3 right = world::quarter_turned(first.facing, 1);
        constexpr float kApart = 1.2F;
        world::Position beside = first.feet;
        bool found = false;
        for (int ring = 1; ring <= 4 && !found; ++ring) {
            const float out = kApart * static_cast<float>(ring);
            for (const world::Vec3 way : {right * out, right * -out, first.facing * -out}) {
                beside = world::moved(first.feet, way + world::Vec3(0.0F, 0.3F, 0.0F));
                found = clear_of_others(playing, beside);
                if (found) {
                    break;
                }
            }
        }
        player.start = beside;
        playing.journey = journey_of(player);
        return;
    }
    for (int attempt = 0; attempt < kStartTries; ++attempt) {
        const world::Cell from = asked.value_or(new_start(*map_, number, attempt));
        const std::int32_t ground =
            world::land_top(*level_.land, world::position_of({from.x, 0, from.z}));
        const std::string name = player.name;
        player = world::Player{};
        player.number = number;
        player.name = name;
        player.start = world::position_of(
            {from.x, world::floor_divide(ground, world::kStepsPerCell) + 1, from.z});
        playing.journey = journey_of(player);
        static_cast<void>(playing.journey->place_ahead());
        if (asked || !player.sites.empty()) {
            break;
        }
        logging::info(kLog,
                      "no way could be placed for player {} at {:.3f} km east, {:.3f} km south; "
                      "trying somewhere else",
                      number, from.x / (1000.0 * world::kCellsPerMetre),
                      from.z / (1000.0 * world::kCellsPerMetre));
    }
}

void Host::leave(session::ClientId client, Seat seat) {
    // Whoever sits there next says who they are.
    if (const auto known = known_.find(client); known != known_.end()) {
        known->second.accounts.erase(seat);
    }
    Playing* playing = in_seat(client, seat);
    if (playing == nullptr) {
        return;
    }
    if (!world_ && !playing->lifted) {
        // Nothing is kept of a character in a level on its own: it is
        // destroyed, and the keys it held are first given back to the
        // level, or they would be destroyed with it.
        lay_keys(playing->character);
    }
    // In a world it is away, kept with all it holds until its player is
    // back.
    keep();
    lift(*playing);
    // What is being looked for for them is not waited for.
    if (playing->searching.valid()) {
        abandoned_.push_back(std::move(playing->searching));
    }
    std::erase_if(playing_, [&](const auto& each) { return each.get() == playing; });
    server_->unseat(client, seat);
}

bool Host::clear_of_others(const Playing& playing, const world::Position& at) const {
    constexpr float kClear = 1.0F;
    return std::ranges::all_of(playing_, [&](const auto& other) {
        if (other.get() == &playing || other->lifted) {
            return true;
        }
        const world::Vec3 off = world::from_to(feet(*other), at);
        return std::hypot(off.x, off.z) >= kClear || std::abs(off.y) >= 2.0F * kClear;
    });
}

void Host::lay_keys(sim::CharacterId character) {
    for (const sim::Seen& held : simulation_->held(character)) {
        const sim::Value* carried = simulation_->carried(held.id, "lock");
        const double* number = carried != nullptr ? std::get_if<double>(carried) : nullptr;
        if (held.kind != "key" || number == nullptr) {
            continue;
        }
        const auto lock = std::ranges::find_if(level_.locks, [&](const world::Lock& each) {
            return static_cast<double>(each.id) == *number;
        });
        if (lock != level_.locks.end()) {
            // From over where its holder is to over where it is to lie.
            did(Laid{.thing = held.id, .at = lock->key},
                std::vector{over(character), column_over(lock->key)});
            simulation_->lay(held.id, lock->key);
        }
    }
}

void Host::start_again(Playing& playing, const world::Position& feet) {
    // In a level on its own, the keys this one held lie where they lay
    // again; and with nobody else in, so does every other, and every door
    // is shut. With others in, the rest of the level is as they have left
    // it.
    if (!world_ && !playing.lifted) {
        lay_keys(playing.character);
    }
    lift(playing);
    playing.lifted = false;
    playing.portals = 0;
    if (!world_ && playing_.size() == 1) {
        for (const world::Lock& lock : level_.locks) {
            hear(key_lies(lock));
            hear(door_shut(lock));
        }
    }
    add_character(playing.character, feet, std::exchange(playing.holding, {}));
}

void Host::keep() {
    if (!world_ || !world_->store) {
        return;
    }
    // The sites that have been placed since the world was last kept, the
    // things and the players who are in, all at once or not at all.
    // The store takes them and writes them behind: nothing here waits for
    // the disk.
    // If something could not be written, it may have been a site: every
    // site placed since the world was opened is given again, since one that
    // is missing leaves those after it, and the players, unreadable.
    const bool lost = world_->store->lost();
    if (lost) {
        world_->kept_sites = world_->opened_sites;
    }
    store::Batch batch;
    batch.put(std::string(kFormatKey), record_of(kFormat));
    const std::deque<world::PlacedSite>& placed = world_->places->sites();
    for (; world_->kept_sites < placed.size(); ++world_->kept_sites) {
        const world::PlacedSite& site = placed.at(world_->kept_sites);
        batch.put(numbered(kSites, site.number), record_of(site.placement));
    }
    // The things are kept by the column they are over, each column its
    // own; and what a character holds with its player, read when that
    // player comes in and at no other time.
    batch.put(std::string(kThingsKey), record_of(sim::at_rest(simulation_->save().things)));
    shelf_->keep(batch, simulation_->columns(), lost);
    for (const std::unique_ptr<Playing>& playing : playing_) {
        world::Player& player = playing->player;
        // One whose character has been taken out of the world is kept as
        // it was left.
        if (!playing->lifted) {
            player.feet = feet(*playing);
        }
        batch.put(numbered(kPlayers, player.number), record_of(player));
        const std::vector<sim::Thing> holding = simulation_->has(playing->character)
                                                    ? simulation_->holding(playing->character)
                                                    : playing->holding;
        batch.put(numbered(kHolding, player.number), record_of(holding));
    }
    world_->store->write(std::move(batch));
}

const std::deque<world::PlacedSite>& Host::sites() const {
    static const std::deque<world::PlacedSite> kNone;
    return world_ ? world_->places->sites() : kNone;
}

// Tells the client where a player's way has got to, if it has not been
// told as much already.
void Host::tell_going(Playing& playing) {
    if (!playing.journey) {
        return;
    }
    const Going going{
        .seat = playing.seat,
        .site = playing.journey->going_to(),
        .done = playing.player.done,
    };
    if (playing.going != going) {
        playing.going = going;
        server_->tell(playing.client, going);
    }
}

// The ground is made with the land's surface taken away over the cuttings
// of the sites that have been placed; and the client is told of each.
void Host::hole_new_sites() {
    if (holed_ == sites().size()) {
        return;
    }
    for (; holed_ < sites().size(); ++holed_) {
        const world::PlacedSite& site = sites().at(holed_);
        if (level_.land) {
            level_.land->holes.push_back(site.hole);
        }
        if (server_ != nullptr) {
            server_->tell_all(Placed{.site = site});
        }
        // Every follower has every site, whatever it holds.
        did(Sited{.number = site.number, .placement = site.placement}, std::nullopt);
        // Its locks are told of once, as it is placed: those of a site
        // that was kept are among the things that were.
        if (simulation_) {
            for (const world::Lock& lock : site.dungeon.locks) {
                hear(key_lies(lock));
                hear(door_shut(lock));
            }
        }
    }
    // What is gathered round the characters has changed. There is no
    // simulation yet as the host is made, with what was kept.
    if (simulation_) {
        simulation_->placed();
    }
}

// In the world scene: when a portal has put a character somewhere, and
// that is the way out of the site its player was going to, the world is
// kept.
void Host::came_through_portal(Playing& playing) {
    if (!playing.journey || !playing.journey->came_out(feet(playing))) {
        return;
    }
    look_for_next(playing);
    keep();
}

void Host::follow(Playing& playing) {
    if (!playing.journey) {
        return;
    }
    const world::Position at = feet(playing);
    playing.ticks += 1;
    if (playing.ticks % sim::kTicksPerSecond == 0) {
        world::walked(playing.player.trail, at);
    }
    if (playing.journey->went_in(at)) {
        look_for_next(playing);
        keep();
    }
}

// Looks for the next site of a player's way, if one is wanted and none is
// being looked for: one at a time, for all the players, since each is
// looked for clear of the sites there are when the looking starts.
void Host::look_for_next(Playing& playing) {
    if (!playing.journey ||
        std::ranges::any_of(playing_, [](const auto& each) { return each->searching.valid(); })) {
        return;
    }
    std::vector<world::Position> others;
    for (const std::unique_ptr<Playing>& other : playing_) {
        if (other.get() != &playing) {
            others.push_back(feet(*other));
        }
    }
    if (std::optional<world::Journey::Search> search =
            playing.journey->wanted(feet(playing), others)) {
        playing.searching = work::aside([search = std::move(*search)] { return search.look(); });
    }
}

// Once a site that was being looked for has been found, places it, with a
// hole in the land over its cutting, and keeps the world; and looks for the
// one after for whoever wants one, the others before this player.
void Host::place_what_was_found(Playing& playing) {
    if (!playing.searching.ready()) {
        return;
    }
    if (const std::optional<std::uint32_t> placed =
            playing.journey->place(playing.searching.take())) {
        logging::info(kLog, "site {} placed, where it would be noticed for {:.0f} s", *placed,
                      playing.journey->noticed());
        hole_new_sites();
    } else {
        logging::info(kLog, "no site could be placed next");
    }
    keep();
    const auto self =
        std::ranges::find(playing_, &playing, [](const auto& each) { return each.get(); });
    const std::size_t at = static_cast<std::size_t>(self - playing_.begin());
    for (std::size_t next = 1; next <= playing_.size(); ++next) {
        look_for_next(*playing_.at((at + next) % playing_.size()));
    }
}

std::unique_ptr<session::Game> host(world::Dungeon level, std::optional<WorldState> world,
                                    std::shared_ptr<const world::MapLand> map, bool bot,
                                    Recipe made_from) {
    return std::make_unique<Host>(std::move(level), std::move(world), std::move(map), bot,
                                  std::move(made_from));
}

} // namespace game
