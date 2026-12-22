#include "game/host.h"

#include "chance/chance.h"
#include "game/locks.h"
#include "land/map.h"
#include "logging/logging.h"
#include "places/kept.h"
#include "record/cbor.h"
#include "record/fields.h"
#include "record/value.h"
#include "sim/kept.h"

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
//   site/N           site N as it is placed: world::Placement, read when
//                    the site is first wanted
//   site_over/E/S/N  with nothing: site N is over the column of sectors E
//                    east and S south, where it is found from
//   player/N         player N: world::Player
//   holding/N        what player N's character holds, all the way down:
//                    a list of sim::Thing, read when that player comes in
//
// The way of keeping the world. It goes up when what is kept can no longer
// be read as it is, and then a world kept the old way is left where it is
// and a new one begun; adding a field to what is kept does not need that
// (see record/fields.h).
constexpr std::uint64_t kFormat = 9;
constexpr const char* kWorldFolder = "world";
// In that folder, claimed by the host that has the world open.
constexpr const char* kClaimFile = "open.lock";
constexpr std::string_view kFormatKey = "world/format";
constexpr std::string_view kThingsKey = "world/things";
constexpr std::string_view kSites = "site/";
constexpr std::string_view kSitesOver = "site_over/";
constexpr std::string_view kNextSiteKey = "world/next_site";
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
// folder things are kept in, claimed first for this host alone. One kept
// another way than this is moved aside, and a new one begun. False, and says
// why, if it cannot be opened; `taken` is whether another host has it.
bool open_store(const std::filesystem::path& keep, WorldState& state, bool& taken) {
    const std::filesystem::path folder = keep / kWorldFolder;
    const std::filesystem::path claimed = folder / kClaimFile;
    state.claim = files::Claim::of(claimed, taken);
    if (!state.claim) {
        logging::error(kLog, "the world kept in {} {}", folder.string(),
                       taken ? "is already open, here or in another program"
                             : "cannot be claimed: its folder cannot be written to");
        return false;
    }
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
        // Not every system moves a folder with a file open in it.
        state.claim.reset();
        const std::filesystem::path aside = keep / std::format("world-format-{}", format);
        std::error_code error;
        std::filesystem::remove_all(aside, error);
        std::filesystem::rename(folder, aside, error);
        logging::warn(kLog,
                      "the world in {} is kept another way than this program keeps one, and has "
                      "been moved to {}; a new world is begun",
                      folder.string(), aside.string());
        state.claim = files::Claim::of(claimed, taken);
        store = error || !state.claim ? nullptr : store::Store::open(folder, &why);
    }
    if (!store) {
        logging::error(kLog, "the world kept in {} cannot be opened: {}", folder.string(), why);
    }
    state.store = std::move(store);
    return state.store != nullptr;
}

// The key that says a site is over a column of sectors; and all those of a
// column begin with the first of these.
std::string over_key(world::Sector column) {
    return std::format("{}{}/{}/", kSitesOver, column.x, column.z);
}

std::string over_key(world::Sector column, std::uint32_t number) {
    return std::format("{}{:010}", over_key(column), number);
}

// The sites of a world as its store keeps them: each by its number, and
// found by the columns it is over.
class StoredSites final : public places::SitesKept {
public:
    explicit StoredSites(store::Store& store) : store_(store) {}

    [[nodiscard]] std::vector<std::uint32_t> over(world::Sector column) override {
        const std::string prefix = over_key(column);
        std::vector<std::uint32_t> numbers;
        store_.scan(prefix, [&](std::string_view key, std::string_view) {
            const std::string_view digits = key.substr(prefix.size());
            std::uint32_t number = 0;
            const auto read = std::from_chars(digits.data(), digits.data() + digits.size(), number);
            if (read.ec == std::errc() && number != 0) {
                numbers.push_back(number);
            }
            return true;
        });
        return numbers;
    }

    [[nodiscard]] std::optional<places::Placement> kept(std::uint32_t number) override {
        const std::optional<std::string> bytes = store_.get(numbered(kSites, number));
        places::Placement placement;
        if (!bytes || !read_record(*bytes, placement)) {
            return std::nullopt;
        }
        return placement;
    }

private:
    store::Store& store_;
};

// Reads the world's things, and what its sites are found by, from where it
// is kept, if anything has been: no site is read until it is wanted.
// False, and says why, if it cannot be read.
bool read_world(WorldState& state) {
    bool good = true;
    state.sites_kept = std::make_unique<StoredSites>(*state.store);
    state.places->kept_by(*state.sites_kept);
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
        // With which way the world is kept, or a host stopped before it
        // keeps anything else would leave one that cannot be told.
        batch.put(std::string(kFormatKey), record_of(kFormat));
        batch.put(std::string(account::kRealmKey), record_of(account::bytes_of(state.realm)));
        state.store->write(std::move(batch));
    }
    if (!good) {
        logging::error(kLog, "what is kept of the world cannot be read");
    }
    // The number the next site gets: no number is ever given twice, since
    // what was a site's, its locks among it, goes by its number.
    std::uint32_t next = 0;
    if (const std::optional<std::string> kept = state.store->get(kNextSiteKey);
        kept && read_record(*kept, next)) {
        state.places->next_is(next);
    }
    return good;
}

// The player kept as `number`, if there is one. False, and says why, if
// they cannot be read.
bool read_player(const WorldState& state, std::uint64_t number,
                 std::optional<places::Player>& kept) {
    const std::optional<std::string> bytes = state.store->get(numbered(kPlayers, number));
    if (!bytes) {
        return true;
    }
    places::Player player;
    if (!read_record(*bytes, player) || !places::sound(player) ||
        std::ranges::any_of(player.sites,
                            [&](std::uint32_t site) { return site >= state.places->next(); })) {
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
std::vector<places::Trail> others_trails(store::Store& store, std::uint64_t number) {
    std::vector<places::Trail> trails;
    store.scan(kPlayers, [&](std::string_view key, std::string_view bytes) {
        places::Player other;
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
world::Cell new_start(const land::MapLand& map, std::uint64_t number, int attempt) {
    if (number == 1 && attempt == 0) {
        return kWorldStart;
    }
    chance::Stream chance(chance::scrambled((number << 8U) + static_cast<std::uint64_t>(attempt)));
    constexpr std::int32_t kHalfWorld = (world::kWorldSectors / 2) * world::kSectorCells;
    const auto anywhere = [&chance] { return chance.between(-kHalfWorld, kHalfWorld - 1); };
    // Land that stands this far out of the sea, in steps: ten metres.
    constexpr std::int32_t kDry = 10 * world::kStepsPerMetre;
    world::Cell cell(anywhere(), 0, anywhere());
    for (int tries = 0; tries < 200 && map.height(cell.x, cell.z, 1024) < kDry; ++tries) {
        cell = world::Cell(anywhere(), 0, anywhere());
    }
    return cell;
}

// A site is over a part of the simulation if anything in that part could
// stand on it: a little further than the site reaches, since ground is
// gathered that far round a body (sim::kGroundChunks). In cells.
constexpr std::int32_t kRound = (sim::kGroundChunks + 2) * world::kChunkCells;

// How far off a site is shown to a client with a character there, in cells,
// seen from above: whole, and only what is seen of it from outside. It
// stays as it was shown for a little further than it would come to be
// shown so, so that one at the edge is not made over and over.
constexpr std::int32_t kWholeWithin = 256 * world::kCellsPerMetre;
constexpr std::int32_t kWholeKept = 384 * world::kCellsPerMetre;
constexpr std::int32_t kSeenWithin = 2000 * world::kCellsPerMetre;
constexpr std::int32_t kSeenKept = 2200 * world::kCellsPerMetre;

// The square of the grid that a column of sectors is, with so many columns
// more each way: from the first cell to the one past the last.
struct Square {
    world::Cell low;
    world::Cell high;
};
Square square_of(Where column, std::int32_t more = 0) {
    const std::int32_t across = world::kSectorCells;
    return {
        .low = world::Cell((column.x - more) * across, 0, (column.z - more) * across),
        .high = world::Cell((column.x + more + 1) * across, 0, (column.z + more + 1) * across),
    };
}

// How far the nearest of some cells is from all that a site takes up, seen
// from above, in cells: further than anything, with none.
double off(const world::Box& extent, const std::vector<world::Cell>& from) {
    double least = std::numeric_limits<double>::infinity();
    for (const world::Cell at : from) {
        const std::int32_t east =
            std::max({extent.low.x - at.x, at.x - (extent.low.x + extent.size.x), 0});
        const std::int32_t south =
            std::max({extent.low.z - at.z, at.z - (extent.low.z + extent.size.z), 0});
        least = std::min(least, std::hypot(east, south));
    }
    return least;
}

// A number that goes with something a rule said, by name: nothing if there
// is none, or it is less than nought.
std::optional<double> number_in(const sim::Message& message, std::string_view name) {
    const sim::Value* value = sim::value_of(message.with, name);
    const double* number = value != nullptr ? std::get_if<double>(value) : nullptr;
    return number != nullptr && *number >= 0.0 ? std::optional(*number) : std::nullopt;
}

} // namespace

std::optional<Opened> open_world(const land::MapLand& map, const WorldSetup& setup, bool* taken) {
    WorldState state;
    state.places = std::make_unique<places::Places>();
    state.start = setup.start;
    if (setup.keep) {
        bool open_already = false;
        const bool opened = open_store(*setup.keep, state, open_already);
        if (taken != nullptr) {
            *taken = open_already;
        }
        if (!opened || !read_world(state)) {
            return std::nullopt;
        }
    }
    world::Level level = land::mapped_land(map, setup.start.value_or(kWorldStart), kLandReach,
                                           setup.block, setup.levels);
    if (!level.land) {
        return std::nullopt;
    }
    return Opened{.state = std::move(state), .level = std::move(level)};
}

Host::Host(world::Level level, std::optional<WorldState> world,
           std::shared_ptr<const land::MapLand> map, bool bot, Recipe made_from, sim::Kinds kinds)
    : map_(std::move(map)), level_(std::move(level)), made_from_(std::move(made_from)),
      world_(std::move(world)), bot_(bot) {
    stand_sites();
    // The ground of a land is made where a character is, chunk by chunk.
    const sim::Ground ground = level_.land && level_.land->levels >= 2
                                   ? game::land_ground_of(*level_.land)
                                   : sim::Ground();
    simulation_ = std::make_unique<sim::Simulation>(
        level_.pieces, ground, level_.portals,
        world_ ? game::placed_near(*world_->places) : sim::Nearby(), std::move(kinds));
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
// placed in it, and whether the host keeps accounts. Of the sites it is
// told as its players' characters come near them.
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
    sees_[client];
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
    sees_.erase(client);
}

// The sites a client's own simulation is to have: those over the parts it
// holds, each as it now is. It is told to put the ones it lacks or has
// otherwise, and to take away the ones it has no part under any longer.
std::vector<Change> Host::holding(session::ClientId client, const std::vector<Where>& parts,
                                  bool anew) {
    stand_sites();
    Sees& sees = sees_[client];
    if (anew) {
        sees.follows.clear();
    } else if (sees.followed_as_of == last_stamp_ && sees.parts == parts) {
        // Nothing it holds has changed, and no site has.
        return {};
    }
    sees.followed_as_of = last_stamp_;
    sees.parts = parts;
    std::map<std::uint32_t, std::uint64_t> wanted;
    if (world_) {
        const places::Places& places = *world_->places;
        const world::Cell round(kRound, 0, kRound);
        for (const Where part : parts) {
            const Square near = square_of(part);
            for (const places::PlacedSite* site :
                 places.over(near.low - round, near.high + round)) {
                wanted.emplace(site->number, standing_.at(site->number));
            }
        }
    }
    std::map<std::uint32_t, std::uint64_t>& has = sees.follows;
    std::vector<Change> changes;
    for (const auto& [number, stamp] : has) {
        if (!wanted.contains(number)) {
            changes.emplace_back(Unsited{.number = number});
        }
    }
    for (const auto& [number, stamp] : wanted) {
        const auto had = has.find(number);
        if (had == has.end() || had->second != stamp) {
            changes.emplace_back(
                Sited{.number = number, .placement = sites().at(number).placement});
        }
    }
    has = std::move(wanted);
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

// After a tick. What the rules said to the world in it is done: that is
// how anything is placed, changed or taken away. In the world scene, a
// second at a time, where each character is goes on its player's trail;
// and once a site that was looked for has been found, it is placed, and
// the clients told.
void Host::ticked() {
    hear_rules();
    for (const std::unique_ptr<Playing>& playing : playing_) {
        // One that is out of the world goes nowhere in it.
        if (!playing->lifted) {
            follow(*playing);
        }
        place_what_was_found(*playing);
        tell_going(*playing);
    }
    stand_sites();
    look_round();
    show_sites();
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
    if (world_) {
        const Square near = square_of(column, 1);
        for (const places::PlacedSite* site : world_->places->over(near.low, near.high)) {
            std::ranges::for_each(site->dungeon.portals, leads);
        }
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
    // What it will stand on is here before it is.
    look_near(spawn);
    did(Added{.character = id, .spawn = spawn, .holding = holding},
        std::vector{column_over(spawn)});
    simulation_->add(id, spawn, std::move(holding));
}

// Has the sites that are kept and are near a place be here: those over
// the parts of the simulation that a character there wakes, and those
// beside them, which is further than anything there can stand on. And the
// same round every character there is.
void Host::look_near(const world::Position& at) {
    if (!world_) {
        return;
    }
    const Square near = square_of(column_over(at), 2);
    if (world_->places->look(near.low, near.high)) {
        stand_sites();
    }
}

void Host::look_round() {
    for (const std::unique_ptr<Playing>& playing : playing_) {
        if (!playing->lifted) {
            look_near(feet(*playing));
        }
    }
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
        land::land_top(*level_.land, world::position_of({beside.x, 0, beside.z}));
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
            places::Player kept;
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
        const places::Player& player = playing->player;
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
    std::optional<places::Player> kept;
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
    places::Player& player = joined.player;
    // The sites placed for a new character, as its way begins.
    std::vector<std::uint32_t> placed;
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
        placed = begin(joined);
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
    for (const std::uint32_t site : placed) {
        site_placed(site);
    }
    stand_sites();
    show_sites();
    tell_going(joined);
    look_for_next(joined);
    keep();
}

// A player's way through the world, on its land, kept clear of where the
// other characters that are kept have been. None outside a world.
std::unique_ptr<places::Journey> Host::journey_of(places::Player& player) {
    if (!world_ || !level_.land) {
        return nullptr;
    }
    return std::make_unique<places::Journey>(*level_.land, *world_->places, player,
                                             world_->store
                                                 ? others_trails(*world_->store, player.number)
                                                 : std::vector<places::Trail>());
}

std::vector<std::uint32_t> Host::begin(Playing& playing) {
    if (!world_ || !level_.land) {
        return {};
    }
    const std::optional<world::Cell> asked = world_->start;
    places::Player& player = playing.player;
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
        return {};
    }
    std::vector<std::uint32_t> placed;
    for (int attempt = 0; attempt < kStartTries; ++attempt) {
        const world::Cell from = asked.value_or(new_start(*map_, number, attempt));
        const std::int32_t ground =
            land::land_top(*level_.land, world::position_of({from.x, 0, from.z}));
        const std::string name = player.name;
        player = places::Player{};
        player.number = number;
        player.name = name;
        player.start = world::position_of(
            {from.x, world::floor_divide(ground, world::kStepsPerCell) + 1, from.z});
        playing.journey = journey_of(player);
        placed = playing.journey->place_ahead();
        if (asked || !player.sites.empty()) {
            break;
        }
        logging::info(kLog,
                      "no way could be placed for player {} at {:.3f} km east, {:.3f} km south; "
                      "trying somewhere else",
                      number, from.x / (1000.0 * world::kCellsPerMetre),
                      from.z / (1000.0 * world::kCellsPerMetre));
    }
    return placed;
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
    // What is being looked for for them is not waited for: and whoever
    // waited for it to be done, to have their own looked for, waits no
    // longer.
    const bool looking = playing->searching.valid();
    if (looking) {
        abandoned_.push_back(std::move(playing->searching));
    }
    std::erase_if(playing_, [&](const auto& each) { return each.get() == playing; });
    server_->unseat(client, seat);
    for (std::size_t next = 0; looking && next < playing_.size(); ++next) {
        look_for_next(*playing_.at(next));
    }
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
    // The sites that have been placed, changed or taken away since the
    // world was last kept, the things and the players who are in, all at
    // once or not at all.
    // The store takes them and writes them behind: nothing here waits for
    // the disk.
    // If something could not be written, it may have been a site: every
    // one touched since the world was opened is given again.
    const bool lost = world_->store->lost();
    if (lost) {
        for (const auto& [number, was_over] : world_->changed_sites) {
            world_->unkept_sites.try_emplace(number, was_over);
        }
    }
    store::Batch batch;
    batch.put(std::string(kFormatKey), record_of(kFormat));
    // Each site with the columns it is over, which it is found from: those
    // it was kept as over first taken out.
    for (const auto& [number, was_over] : std::exchange(world_->unkept_sites, {})) {
        for (const world::Sector column : was_over) {
            batch.erase(over_key(column, number));
        }
        if (const places::PlacedSite* site = world_->places->find(number)) {
            batch.put(numbered(kSites, number), record_of(site->placement));
            for (const world::Sector column : places::columns_over(site->placement.site)) {
                batch.put(over_key(column, number), std::string());
            }
        } else {
            batch.erase(numbered(kSites, number));
        }
    }
    batch.put(std::string(kNextSiteKey), record_of(world_->places->next()));
    // The things are kept by the column they are over, each column its
    // own; and what a character holds with its player, read when that
    // player comes in and at no other time.
    batch.put(std::string(kThingsKey), record_of(sim::at_rest(simulation_->save().things)));
    shelf_->keep(batch, simulation_->columns(), lost);
    for (const std::unique_ptr<Playing>& playing : playing_) {
        places::Player& player = playing->player;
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

const std::map<std::uint32_t, places::PlacedSite>& Host::sites() const {
    static const std::map<std::uint32_t, places::PlacedSite> kNone;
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

// The ground is made with the land's surface taken away over the cutting
// of each site there is.
void Host::hole_land() {
    if (!level_.land) {
        return;
    }
    level_.land->holes.clear();
    for (const auto& [number, site] : sites()) {
        level_.land->holes.push_back(site.hole);
    }
}

// The sites that are here and are not standing yet, placed just now or
// read from where they were kept: the land has its hole over each, and the
// simulation its ground. Each has a stamp no site has had, by which a
// client that has it as it was is known to. A player's way reads the sites
// of it for itself, so this is done wherever what stands is gone by.
void Host::stand_sites() {
    // Every site that stands is here: with as many standing as are here,
    // there is none to do.
    if (!world_ || world_->places->sites().size() == standing_.size()) {
        return;
    }
    for (const auto& [number, site] : world_->places->sites()) {
        if (standing_.try_emplace(number, last_stamp_ + 1).second) {
            last_stamp_ += 1;
        }
    }
    hole_land();
    // What is gathered round the characters has changed. There is no
    // simulation yet as the host is made.
    if (simulation_) {
        simulation_->placed();
    }
}

// A site has been placed, or one that was there made again: it is to be
// kept; and it and its locks are told of to the simulation, once. Those of
// a site that was kept are among the things that were.
void Host::site_placed(std::uint32_t number) {
    if (!world_) {
        return;
    }
    WorldState& world = *world_;
    const places::PlacedSite* site = world.places->find(number);
    if (site == nullptr) {
        return;
    }
    world.unkept_sites.try_emplace(number);
    world.changed_sites.try_emplace(number);
    hear(site_stands(*site));
    for (const world::Lock& lock : site->dungeon.locks) {
        hear(key_lies(lock));
        hear(door_shut(lock));
    }
    stand_sites();
}

// What each client is shown of the sites, by how far its players'
// characters are from each: whole, for one near enough to go into; only
// what is seen from outside, as far as a site is seen; and nothing of one
// further off, or for a client with no player. A client is told as that
// changes, and as a site it is shown is changed or taken away.
void Host::show_sites() {
    if (!world_) {
        return;
    }
    // A character that has gone less far than this since a client's sites
    // were last looked at has not changed which they are, in cells.
    constexpr std::int32_t kMoved = 8 * world::kCellsPerMetre;
    places::Places& places = *world_->places;
    const auto still = [](world::Cell was, world::Cell now) {
        return std::abs(was.x - now.x) < kMoved && std::abs(was.z - now.z) < kMoved;
    };
    for (auto& [client, sees] : sees_) {
        std::vector<world::Cell> from;
        for (const std::unique_ptr<Playing>& playing : playing_) {
            if (playing->client == client) {
                from.push_back(world::cell_of(feet(*playing)));
            }
        }
        if (sees.as_of == last_stamp_ && std::ranges::equal(sees.from, from, still)) {
            continue;
        }
        // The sites that are kept and are as near as one is shown are here
        // first.
        const world::Cell reach(kSeenKept, 0, kSeenKept);
        bool came = false;
        for (const world::Cell at : from) {
            came = places.look(at - reach, at + reach + world::Cell(1, 0, 1)) || came;
        }
        if (came) {
            stand_sites();
        }
        sees.as_of = last_stamp_;
        sees.from = std::move(from);
        show_sites_to(client, sees);
    }
}

void Host::show_sites_to(session::ClientId client, Sees& sees) {
    if (!world_) {
        return;
    }
    const places::Places& places = *world_->places;
    // Those it is shown that are no longer to be.
    std::erase_if(sees.shown, [&](const auto& shown) {
        const places::PlacedSite* site = places.find(shown.first);
        if (site != nullptr && off(site->extent, sees.from) <= kSeenKept) {
            return false;
        }
        server_->tell(client, Unplaced{.number = shown.first});
        return true;
    });
    // Those that are as near as one is shown, each once.
    std::map<std::uint32_t, const places::PlacedSite*> near;
    const world::Cell reach(kSeenKept, 0, kSeenKept);
    for (const world::Cell at : sees.from) {
        for (const places::PlacedSite* site :
             places.over(at - reach, at + reach + world::Cell(1, 0, 1))) {
            near.emplace(site->number, site);
        }
    }
    for (const auto& [number, found] : near) {
        const places::PlacedSite& site = *found;
        const double far = off(site.extent, sees.from);
        const auto was = sees.shown.find(number);
        const bool had = was != sees.shown.end();
        const Shown now{
            .stamp = standing_.at(number),
            .whole = far <= kWholeWithin || (had && was->second.whole && far <= kWholeKept),
        };
        if (had ? was->second == now : far > kSeenWithin) {
            continue;
        }
        server_->tell(
            client,
            Placed{.site = now.whole ? site : places::placed_outside(number, site.placement)});
        sees.shown.insert_or_assign(number, now);
    }
}

// What was a site's is no more: its keys and doors that lie are taken
// away by the partitions they are over, and it is to be kept as it now is,
// or as gone.
void Host::forget_site(const places::PlacedSite& site) {
    if (!world_) {
        return;
    }
    WorldState& world = *world_;
    const std::vector<world::Sector> over = places::columns_over(site.placement.site);
    world.unkept_sites.insert_or_assign(site.number, over);
    world.changed_sites.insert_or_assign(site.number, over);
    hear(site_gone(site));
    for (const world::Lock& lock : site.dungeon.locks) {
        for (Heard& gone : lock_gone(lock)) {
            hear(std::move(gone));
        }
    }
}

// A site has another dungeon, made from another seed, in the place it
// has: it is the same site, changed, to everyone who is told.
void Host::change_site(std::uint32_t number, std::uint64_t seed) {
    if (!world_) {
        return;
    }
    places::Places& places = *world_->places;
    const places::PlacedSite* site = places.find_kept(number);
    if (site == nullptr || site->placement.seed == seed) {
        return;
    }
    places::Placement placement = site->placement;
    placement.seed = seed;
    const places::PlacedSite was = *site;
    try {
        static_cast<void>(places.put(number, placement));
    } catch (const std::exception&) {
        // No dungeon can be made of that seed there: it is as it was.
        return;
    }
    forget_site(was);
    // Told of again, as it now is.
    standing_.erase(number);
    site_placed(number);
    keep();
}

void Host::take_site(std::uint32_t number) {
    if (!world_) {
        return;
    }
    places::Places& places = *world_->places;
    const places::PlacedSite* site = places.find_kept(number);
    if (site == nullptr) {
        return;
    }
    forget_site(*site);
    static_cast<void>(places.remove(number));
    standing_.erase(number);
    last_stamp_ += 1;
    // A way it was on goes on past it.
    for (const std::unique_ptr<Playing>& playing : playing_) {
        if (playing->journey) {
            playing->journey->pass_over();
        }
    }
    hole_land();
    if (simulation_) {
        simulation_->placed();
    }
    keep();
}

// What the rules of the simulation said to the world in the tick just
// taken (sim::Turn::world), which is how anything is done to what is on the
// land: only a rule asks, and rules are the game's own.
//
//   place     kind ("site"), along (a character), after (a site): one more
//             site is wanted further along the way of that character,
//             which has gone into the dungeon of the site of that number
//   replace   site, seed: the site of that number is made again from
//             another seed, where it is
//   unplace   site: the site of that number is taken away
//
// And what a rule tells of a player's way, which is kept here:
//
//   through   site, who (a character): that character has come out of the
//             way out of the site of that number
void Host::hear_rules() {
    // What is asked may bring more to be said: what was said is taken first.
    const std::vector<sim::Message> said = simulation_->said();
    for (const sim::Message& message : said) {
        const std::optional<double> site = number_in(message, "site");
        const std::optional<double> seed = number_in(message, "seed");
        if (message.what == "place") {
            place_along(message);
        } else if (message.what == "through") {
            went_through(message);
        } else if (message.what == "unplace" && site) {
            take_site(static_cast<std::uint32_t>(*site));
        } else if (message.what == "replace" && site && seed) {
            change_site(static_cast<std::uint32_t>(*site), static_cast<std::uint64_t>(*seed));
        }
    }
}

// The player whose character something said names, if they are in.
Host::Playing* Host::named_in(const sim::Message& message, std::string_view name) {
    const sim::Value* value = sim::value_of(message.with, name);
    const sim::Ref* who = value != nullptr ? std::get_if<sim::Ref>(value) : nullptr;
    if (who == nullptr) {
        return nullptr;
    }
    const auto found = std::ranges::find_if(playing_, [&](const std::unique_ptr<Playing>& each) {
        return each->character == who->id && !each->lifted;
    });
    return found != playing_.end() ? found->get() : nullptr;
}

// A rule has asked for one more site along a player's way, their character
// having gone into the dungeon of a site: if that was the site they were to
// go into next, it is looked for, aside while the world goes on, and the
// world is kept.
void Host::place_along(const sim::Message& asked) {
    const sim::Value* kind = sim::value_of(asked.with, "kind");
    const auto* named = kind != nullptr ? std::get_if<std::string>(kind) : nullptr;
    Playing* playing = named_in(asked, "along");
    const std::optional<double> after = number_in(asked, "after");
    if (named == nullptr || *named != "site" || playing == nullptr || !playing->journey || !after) {
        return;
    }
    const auto site = static_cast<std::uint32_t>(*after);
    if (playing->journey->went_in(site)) {
        logging::debug(kLog, "player {} has gone into site {}", playing->player.number, site);
        look_for_next(*playing);
        keep();
    }
}

// A rule has said a player's character came out of the way out of a site:
// if that was the site they were going to, they go on to the next, and the
// world is kept.
void Host::went_through(const sim::Message& said) {
    Playing* playing = named_in(said, "who");
    const std::optional<double> number = number_in(said, "site");
    if (playing == nullptr || !playing->journey || !number) {
        return;
    }
    const auto site = static_cast<std::uint32_t>(*number);
    if (playing->journey->came_out(site)) {
        logging::debug(kLog, "player {} has been through site {}", playing->player.number, site);
        look_for_next(*playing);
        keep();
    }
}

void Host::follow(Playing& playing) {
    if (!playing.journey) {
        return;
    }
    playing.ticks += 1;
    if (playing.ticks % sim::kTicksPerSecond == 0) {
        places::walked(playing.player.trail, feet(playing));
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
    if (std::optional<places::Journey::Search> search =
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
        site_placed(*placed);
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

std::unique_ptr<session::Game> host(world::Level level, std::optional<WorldState> world,
                                    std::shared_ptr<const land::MapLand> map, bool bot,
                                    Recipe made_from, sim::Kinds kinds) {
    return std::make_unique<Host>(std::move(level), std::move(world), std::move(map), bot,
                                  std::move(made_from), std::move(kinds));
}

} // namespace game
