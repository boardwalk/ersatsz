// Checks the host with several players: that they join in seats of their
// own, as the characters they ask for or as new ones, and are refused a
// character someone is playing; that each is asked for what its own player
// asks; that characters stop each other; and, in a world that is kept,
// that a new player comes in beside the one who is there, that one who
// leaves is kept and comes back where they were, and that the world and
// its characters are there when it is opened again. The world's land is
// that of a map made level, kept in a folder of its own under the
// system's temporary folder, which is taken away after.
//
//     ersatsz-hostcheck MAP
//
// MAP is a map as ersatsz-mapgen writes one: a small one is enough.

#include "account/account.h"
#include "chance/chance.h"
#include "common/check.h"
#include "dungeon/generator.h"
#include "game/host.h"
#include "game/level.h"
#include "game/planner.h"
#include "land/map.h"
#include "land/map_land.h"
#include "net/datagrams.h"
#include "physics/runtime.h"
#include "places/site.h"
#include "record/cbor.h"
#include "record/fields.h"
#include "session/lag.h"
#include "session/link.h"
#include "session/predictor.h"
#include "session/replica.h"
#include "session/transport.h"
#include "session/wire.h"
#include "sim/encoding.h"
#include "sim/sim.h"
#include "store/store.h"
#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace {

using check::expect;

// What the host has told since it was last asked, taken off the link.
struct Heard {
    std::vector<game::Welcome> welcomes;
    std::vector<game::JoinRefused> refused;
    std::vector<game::CharacterList> lists;
    std::size_t placed = 0;
    // The numbers of the sites told of, and of those told to be gone; and
    // each one told of, as it was told.
    std::vector<std::uint32_t> sites;
    std::vector<std::uint32_t> gone;
    std::map<std::uint32_t, places::Site> told_sites;
    // Whether each was told whole, the last time it was told.
    std::map<std::uint32_t, bool> whole;
    std::size_t worlds = 0;
    int logged_in = 0;
    std::vector<session::SeatCleared> left;
};

// What has come down the host's own link, taken off it and sorted: what a
// client that follows the simulation goes by, and everything, for whoever
// asks what the host said. The players of these checks are the first
// client's, and a client holds the parts of the simulation its own players
// reach: so one that is to follow all that they do follows as the first
// client, as the game's own does.
struct Sorted {
    std::deque<session::HostMessage> following;
    std::deque<session::HostMessage> said;
};

// Kept by the link itself, which is held for as long as the checks run: a
// link made later is then never where an earlier one was, and is not
// taken for it.
Sorted& sorted(const std::shared_ptr<session::Link>& link) {
    static std::map<std::shared_ptr<session::Link>, Sorted> all;
    Sorted& piles = all[link];
    for (; !link->to_client.empty(); link->to_client.pop_front()) {
        session::HostMessage& each = link->to_client.front();
        if (std::holds_alternative<game::WorldInfo>(each) ||
            std::holds_alternative<session::FollowStarted>(each) ||
            std::holds_alternative<session::TickUpdate>(each)) {
            piles.following.push_back(each);
        }
        piles.said.push_back(std::move(each));
    }
    return piles;
}

Heard heard(session::Server& host) {
    host.receive_messages();
    Heard all;
    std::deque<session::HostMessage>& told = sorted(host.get_link()).said;
    for (; !told.empty(); told.pop_front()) {
        const session::HostMessage& each = told.front();
        if (const auto* welcome = std::get_if<game::Welcome>(&each)) {
            all.welcomes.push_back(*welcome);
        } else if (const auto* no = std::get_if<game::JoinRefused>(&each)) {
            all.refused.push_back(*no);
        } else if (const auto* list = std::get_if<game::CharacterList>(&each)) {
            all.lists.push_back(*list);
        } else if (const auto* placed = std::get_if<game::SiteShown>(&each)) {
            all.placed += 1;
            all.sites.push_back(placed->site.number);
            all.told_sites[placed->site.number] = placed->site.placement.site;
            all.whole[placed->site.number] = placed->site.is_complete;
        } else if (const auto* unplaced = std::get_if<game::SiteHidden>(&each)) {
            all.gone.push_back(unplaced->number);
        } else if (std::holds_alternative<game::WorldInfo>(each)) {
            all.worlds += 1;
        } else if (const auto* gone = std::get_if<session::SeatCleared>(&each)) {
            all.left.push_back(*gone);
        } else if (std::holds_alternative<game::LoginAccepted>(each)) {
            all.logged_in += 1;
        }
    }
    return all;
}

Heard asked(session::Server& host, const session::ClientMessage& what) {
    host.get_link()->to_host.push_back(what);
    return heard(host);
}

// A client with a simulation of its own, which it keeps in step with the
// host's by what it is told over a link of its own, and nothing else.
struct Follower {
    // As the host's first client, whose players are the ones these checks
    // play, and which so holds all that they reach; or with `apart`, as a
    // client of its own with no players, which holds nothing.
    explicit Follower(session::Server& host, bool apart = false)
        : Follower(apart ? host.connect() : host.get_link(), apart) {}
    // As a client of its own, by a link of its own.
    Follower(std::shared_ptr<session::Link> own, bool apart) : link(std::move(own)), apart(apart) {
        link->to_host.emplace_back(session::Follow{});
    }

    // Takes what has been told. Whether every tick so far left what it
    // holds as the host's was; and it holds all of the host's simulation
    // that a character is in, for one that holds what every player
    // reaches.
    [[nodiscard]] bool in_step(const session::Server& host) {
        return takes(host) && (apart || has_all(host));
    }

    // Whether it holds every part of the host's simulation that has a
    // character in it. Further off there may be something for a tick that
    // is nobody's to hold: what the world has just said to a part at rest,
    // and what that part's rule then makes, before it rests again.
    [[nodiscard]] bool has_all(const session::Server& host) const {
        return std::ranges::all_of(
            host.get_simulation().get_occupied_columns(), [&](game::PartId part) {
                return std::ranges::binary_search(replica->get_held_parts(), part) ||
                       host.get_simulation().save_column(part).characters.empty();
            });
    }

    // The same of what it holds, and no more.
    [[nodiscard]] bool takes(const session::Server& host) {
        std::deque<session::HostMessage>& told = apart ? link->to_client : sorted(link).following;
        for (; !told.empty(); told.pop_front()) {
            const session::HostMessage& each = told.front();
            if (std::unique_ptr<game::FollowerWorld> world =
                    kinds ? game::create_follower_world(each, kinds())
                          : game::create_follower_world(each)) {
                // The first client is told the world again as each player
                // joins: only the first begins anything.
                if (replica == nullptr) {
                    replica = std::make_unique<session::Replica>(std::move(world));
                }
            } else if (std::holds_alternative<game::SiteShown>(each) ||
                       std::holds_alternative<game::AccountsInfo>(each)) {
                // Not how the simulation goes.
            } else if (replica == nullptr) {
                good = false;
            } else if (const auto* began = std::get_if<session::FollowStarted>(&each)) {
                good = replica->start(*began) && good;
            } else if (const auto* ticked = std::get_if<session::TickUpdate>(&each)) {
                good = replica->apply_tick(*ticked) && good;
                ticks += 1;
                for (const auto& [character, input] : ticked->inputs) {
                    asked_of.insert(character);
                }
                for (const session::CharacterLook& looking : ticked->looks) {
                    looks_of.insert(looking.character);
                }
            }
        }
        // Each tick was held to the host's hash of it as it was taken. How
        // the host stands now is not compared: what it has done since the
        // last tick, a site placed among it, is told with the next.
        return good && replica && replica->is_started() &&
               replica->get_simulation().get_tick() == host.get_simulation().get_tick();
    }

    // Whether its simulation has a character in it.
    [[nodiscard]] bool has(sim::CharacterId character) const {
        return replica != nullptr && replica->get_simulation().has_character(character);
    }

    // How many holes its own level's land has: one for each site it has.
    [[nodiscard]] std::size_t holes() const {
        if (replica == nullptr || !replica->get_world().get_level().land) {
            return 0;
        }
        return replica->get_world().get_level().land->holes.size();
    }

    // Whether, of some sites, it has exactly those that are over the parts
    // it holds, which is as far round each as ground is gathered round a
    // body: the hole over the cutting of each, lowest number first.
    [[nodiscard]] bool has_sites(const std::map<std::uint32_t, places::Site>& sites) const {
        if (replica == nullptr || !replica->get_world().get_level().land) {
            return false;
        }
        constexpr std::int32_t kRound = (sim::kGroundChunks + 2) * world::kChunkCells;
        const auto column = [](std::int32_t cell) {
            return world::divide_down(cell, world::kSectorCells);
        };
        std::vector<world::Box> over;
        for (const auto& [number, site] : sites) {
            const world::Box extent = places::get_site_area(site);
            bool held = false;
            for (std::int32_t south = column(extent.low.z - kRound);
                 south <= column(extent.low.z + extent.size.z + kRound); ++south) {
                for (std::int32_t east = column(extent.low.x - kRound);
                     east <= column(extent.low.x + extent.size.x + kRound); ++east) {
                    held = held || std::ranges::binary_search(replica->get_held_parts(),
                                                              game::PartId{east, 0, south});
                }
            }
            if (held) {
                over.push_back(dungeon::get_cutting_air(site.envelope, site.cutting));
            }
        }
        return replica->get_world().get_level().land->holes == over;
    }

    std::shared_ptr<session::Link> link;
    bool apart;
    std::unique_ptr<session::Replica> replica;
    bool good = true;
    int ticks = 0;
    // The rules of the kinds of object there are, where the host was given
    // others than the game's own.
    std::function<sim::Kinds()> kinds;
    // Every character it has been told anything was asked of, and every
    // one it has been told how the player of looks at the world.
    std::set<sim::CharacterId> asked_of;
    std::set<sim::CharacterId> looks_of;
};

// A client some way from the host: a link with a made-up way between its
// ends, and a simulation that looks ahead of the host's.
struct Far {
    // With `reading`, all that goes between them goes as bytes.
    Far(session::Server& host, const session::LagOptions& setup,
        std::unique_ptr<session::MessageReader> reading = nullptr)
        : lag(host.connect(), setup, std::move(reading)), ahead(lag.get_link()) {}

    // A tick of the client's, with what its players ask, and of the way
    // between: the host's comes after.
    void tick(const std::map<session::Seat, sim::Input>& asked = {}) {
        for (const session::HostMessage& told : ahead.receive_messages()) {
            if (const auto* welcome = std::get_if<game::Welcome>(&told)) {
                welcomes.push_back(*welcome);
            } else if (std::holds_alternative<game::JoinRefused>(told)) {
                refusals += 1;
            } else if (std::holds_alternative<game::CharacterList>(told)) {
                listed += 1;
            } else if (std::holds_alternative<game::LoginDenied>(told)) {
                denied += 1;
            }
        }
        ahead.run_tick(asked);
        const session::PredictionStats stats = ahead.get_stats();
        if (ahead.get_simulation() != nullptr) {
            looked[stats.predicted] = ahead.get_simulation()->hash();
            furthest = std::max(furthest, stats.predicted - stats.confirmed);
        }
        lag.advance();
    }
    // And a tick of the host's after it, whose hash is kept by its tick.
    void turn(session::Server& host, const std::map<session::Seat, sim::Input>& asked = {}) {
        tick(asked);
        host.run_tick();
        hosted[host.get_simulation().get_tick()] = host.get_simulation().hash();
    }

    // How many of the ticks from `from` on that the host has taken were
    // looked ahead to just as the host then took them, and whether all
    // were.
    struct Alike {
        int ticks = 0;
        bool all = true;
    };
    [[nodiscard]] Alike alike(std::uint64_t from) const {
        Alike found;
        for (auto each = hosted.lower_bound(from); each != hosted.end(); ++each) {
            const auto ahead_of = looked.find(each->first);
            if (ahead_of != looked.end()) {
                found.ticks += 1;
                found.all = found.all && ahead_of->second == each->second;
            }
        }
        return found;
    }

    session::LaggedLink lag;
    session::Predictor ahead;
    std::vector<game::Welcome> welcomes;
    int refusals = 0;
    std::size_t listed = 0;
    int denied = 0;
    // The simulation's hash at each tick, as the client last looked ahead
    // to it and as the host took it; and the furthest ahead of what it had
    // been told that the client has been.
    std::map<std::uint64_t, std::uint64_t> looked;
    std::map<std::uint64_t, std::uint64_t> hosted;
    std::uint64_t furthest = 0;
};

// What is asked of a character that walks round a square, a side every
// `side` ticks, with a jump at the middle of each.
sim::Input round_square(int tick, int side) {
    // East, south, west and north.
    constexpr std::array<std::int8_t, 4> kEast = {127, 0, -127, 0};
    constexpr std::array<std::int8_t, 4> kSouth = {0, 127, 0, -127};
    const std::size_t way = static_cast<std::size_t>(tick / side) % kEast.size();
    return {
        .move_x = kEast.at(way),
        .move_z = kSouth.at(way),
        .buttons = tick % side == side / 2 ? sim::kJump : std::uint8_t{0},
    };
}

// The characters there are for a seat of the host's own client, as the
// host lists them.
std::vector<game::CharacterInfo> listed(session::Server& host, session::Seat seat) {
    const Heard all = asked(host, game::ListCharacters{.seat = seat});
    return all.lists.size() == 1 ? all.lists.front().characters
                                 : std::vector<game::CharacterInfo>();
}

// What is said for a seat of the host's own client to be an account's:
// whether it then was. The host makes nothing of a proof but to know it
// again, so any will do.
bool logs_in(session::Server& host, session::Seat seat, const char* name) {
    return asked(host, game::Login{.seat = seat, .name = name, .proof = {1, 2, 3}}).logged_in == 1;
}

float apart(const world::Position& a, const world::Position& b) {
    const world::Vec3 between = world::get_offset(a, b);
    return std::hypot(between.x, between.y, between.z);
}

// A floor twenty metres by ten, to stand on, and a start near its west end.
world::Level floor_level() {
    world::Level level;
    const world::Cell base(5000, 20, -3000);
    level.pieces.push_back(world::make_grid_piece(
        world::Shape::Box, {.low = base + world::Cell(0, -2, 0), .size = {40, 2, 20}},
        world::Surface::Stone, world::Side::East));
    level.start = world::make_position(base + world::Cell(4, 0, 10));
    return level;
}

// Puts a key a metre and a half west of a level's start, and its door far
// east.
void put_lock(world::Level& level, std::uint64_t lock) {
    const auto which = static_cast<double>(lock);
    level.objects.push_back({
        .kind = "key",
        .position = world::add_offset(level.start, {-1.5F, 0.0F, 0.0F}),
        .values = {{"lock", which}},
    });
    level.objects.push_back({
        .kind = "door",
        .position = world::make_position(world::get_cell(level.start) + world::Cell(30, 0, -2)),
        .values = {{"box", world::convert_to_metres({1, 4, 4})}, {"lock", which}},
    });
}

// How many keys of a lock there are among some objects.
std::size_t keys_of(const sim::Simulation& simulation, const std::vector<sim::ObjectInfo>& objects,
                    std::uint64_t lock) {
    return static_cast<std::size_t>(
        std::ranges::count_if(objects, [&](const sim::ObjectInfo& object) {
            const sim::Value* carried = simulation.get_value(object.id, "lock");
            const double* number = carried != nullptr ? std::get_if<double>(carried) : nullptr;
            return object.kind == "key" && number != nullptr &&
                   static_cast<std::uint64_t>(*number) == lock;
        }));
}

// Whether the one key of a lock lies somewhere in a simulation, and
// whether a character holds it.
bool lies(const sim::Simulation& simulation, std::uint64_t lock) {
    std::vector<sim::ObjectInfo> lying = simulation.get_objects();
    std::erase_if(lying, [](const sim::ObjectInfo& object) { return object.owner != 0; });
    return keys_of(simulation, simulation.get_objects(), lock) == 1 &&
           keys_of(simulation, lying, lock) == 1;
}

bool holds(const sim::Simulation& simulation, sim::CharacterId who, std::uint64_t lock) {
    return keys_of(simulation, simulation.get_objects(), lock) == 1 &&
           keys_of(simulation, simulation.get_held_objects(who), lock) == 1;
}

// What is asked of a character that goes west and uses what it comes to.
sim::Input west_using(const sim::Simulation& simulation, sim::CharacterId who) {
    return {.move_x = -127, .use = simulation.find_usable_object(who).value_or(0)};
}

// A client some way off that only follows: a telling takes `kAway` ticks
// to reach it, and its word of how far it has got as long to come back.
struct Followed {
    static constexpr std::uint64_t kAway = 5;

    Followed(session::Server& host, std::shared_ptr<session::Link> to)
        : link(std::move(to)), told(host.get_simulation().get_tick()), seen(told) {}

    // A tick of the host's, and what is told in it: `lost` is a tick whose
    // first telling does not arrive, and with `dark` nothing arrives at
    // either end.
    void turn(session::Server& host, std::uint64_t lost, bool dark) {
        host.run_tick();
        const std::uint64_t now = host.get_simulation().get_tick();
        for (const session::HostMessage& each : link->to_client) {
            if (const auto* ticked = std::get_if<session::TickUpdate>(&each)) {
                tellings += 1;
                times[ticked->tick] += 1;
                if (!dark && (ticked->tick != lost || times[ticked->tick] > 1)) {
                    coming[now + kAway].push_back(ticked->tick);
                }
            }
        }
        link->to_client.clear();
        for (const std::uint64_t tick : coming[now]) {
            has.insert(tick);
            seen = std::max(seen, tick);
        }
        while (has.contains(told + 1)) {
            told += 1;
        }
        if (!dark) {
            saying[now + kAway] = {.received = told, .predicted = told, .newest = seen};
        }
        if (const auto said = saying.find(now); said != saying.end()) {
            link->to_host.emplace_back(said->second);
        }
    }

    // Whether it has every tick that could have reached it.
    [[nodiscard]] bool caught_up(const session::Server& host) const {
        return told + kAway == host.get_simulation().get_tick();
    }

    std::shared_ptr<session::Link> link;
    // What is on its way to it, by when it arrives; its word, by when the
    // host hears it; the ticks it has; how far it has them all; and the
    // newest. And how many tellings there have been, and of each tick.
    std::map<std::uint64_t, std::vector<std::uint64_t>> coming;
    std::map<std::uint64_t, session::FollowProgress> saying;
    std::set<std::uint64_t> has;
    std::uint64_t told;
    std::uint64_t seen;
    std::map<std::uint64_t, int> times;
    std::uint64_t tellings = 0;
};

// A client that follows is told each tick once, however far off it is,
// when nothing is lost: a tick that is on its way, or whose word is, is
// not told again. One that is lost is told again a round trip later, and
// a few after it that have been waited for as long. And a client not
// heard from at all is told little until it is, and then all it lacks.
void checks_telling_again() {
    session::Server host(game::create_host(floor_level(), std::nullopt, nullptr, false));
    static_cast<void>(heard(host));
    const std::shared_ptr<session::Link> link = host.connect();
    link->to_host.emplace_back(session::Follow{.resend = true});
    host.receive_messages();
    Followed client(host, link);
    for (int tick = 0; tick < 200; ++tick) {
        client.turn(host, 0, false);
    }
    expect(client.tellings == 200 && client.caught_up(host),
           "a client some way off is told each tick once when nothing is lost");
    // One tick's telling is lost.
    const std::uint64_t lost = host.get_simulation().get_tick() + 20;
    for (int tick = 0; tick < 100; ++tick) {
        client.turn(host, lost, false);
    }
    expect(client.times[lost] == 2 && client.caught_up(host) &&
               client.tellings - 300 <= 2 * ((2 * Followed::kAway) + 3),
           "a tick that is lost is told again, and no more than a round trip's worth of others");
    // Nothing gets through for two seconds, and then it does.
    const std::uint64_t before = client.tellings;
    for (int tick = 0; tick < 120; ++tick) {
        client.turn(host, 0, true);
    }
    const std::uint64_t dark = client.tellings - before;
    for (int tick = 0; tick < 60; ++tick) {
        client.turn(host, 0, false);
    }
    expect(dark < 300 && client.caught_up(host),
           "a client not heard from is told little until it is heard, and then all it lacks");
}

// A key is never lost by whoever is taking it leaving: whenever they
// leave, before they come to it, as they take it or after, the one key
// lies where it lay.
void checks_key_kept() {
    constexpr std::uint64_t kLock = 7;
    int lost = 0;
    int taken = 0;
    for (int leaves = 0; leaves < 30; ++leaves) {
        world::Level level = floor_level();
        put_lock(level, kLock);
        session::Server host(game::create_host(std::move(level), std::nullopt, nullptr, false));
        static_cast<void>(heard(host));
        static_cast<void>(
            asked(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}}));
        for (int tick = 0; tick < leaves; ++tick) {
            const sim::CharacterId who = host.get_simulation().get_characters().front();
            host.get_link()->to_host.emplace_back(
                session::Input{.seat = 1, .input = west_using(host.get_simulation(), who)});
            host.run_tick();
            taken += holds(host.get_simulation(), who, kLock) ? 1 : 0;
        }
        static_cast<void>(asked(host, game::Leave{.seat = 1}));
        host.run_tick();
        host.run_tick();
        // With nobody in, the level is at rest, and nothing of it is in
        // the simulation: the key is there for the next who comes.
        lost += host.get_simulation().get_objects().empty() ? 0 : 1;
        static_cast<void>(
            asked(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}}));
        host.run_tick();
        lost += lies(host.get_simulation(), kLock) ? 0 : 1;
    }
    expect(lost == 0 && taken > 0,
           "a key lies where it lay whenever the one who was taking it leaves, at "
           "rest while nobody is in and there again for the next who comes");
}

// What players do to a level on its own is left alone by those who come,
// go and are put down again.
void checks_level_shared() {
    world::Level level = floor_level();
    constexpr std::uint64_t kLock = 7;
    put_lock(level, kLock);
    session::Server host(game::create_host(std::move(level), std::nullopt, nullptr, false));
    Follower follower(host);
    static_cast<void>(heard(host));
    static_cast<void>(asked(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}}));
    const Heard second = asked(host, game::Join{.seat = 2, .character = std::nullopt, .name = {}});
    static_cast<void>(asked(host, game::Leave{.seat = 1}));
    const Heard back = asked(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    if (second.welcomes.empty() || back.welcomes.empty()) {
        expect(false, "two players join a level with a lock");
        return;
    }
    const sim::CharacterId stander = second.welcomes.front().character;
    const sim::CharacterId taker = back.welcomes.front().character;
    const sim::Simulation& simulation = host.get_simulation();
    expect(apart(simulation.get_character(taker).feet, simulation.get_character(stander).feet) >
               1.0F,
           "a player who joins when another has left is put clear of those who are in");
    for (int tick = 0; tick < 40 && !holds(simulation, taker, kLock); ++tick) {
        host.get_link()->to_host.emplace_back(
            session::Input{.seat = 1, .input = west_using(simulation, taker)});
        host.run_tick();
    }
    static_cast<void>(asked(
        host, game::MoveCharacter{.seat = 2, .feet = simulation.get_character(stander).feet}));
    host.run_tick();
    host.run_tick();
    expect(holds(simulation, taker, kLock) && !lies(simulation, kLock),
           "one player put down again leaves what another holds alone");
    static_cast<void>(asked(host, game::Leave{.seat = 1}));
    expect(lies(simulation, kLock), "and a key lies where it lay once its holder has left");
    for (int tick = 0; tick < 10; ++tick) {
        host.run_tick();
    }
    expect(follower.in_step(host) && follower.ticks > 5,
           "and through keys taken and put back, the simulation that follows stands as the host's");
}

// A kind for these checks, which counts how many times it has been used.
class Bell final : public sim::Kind {
public:
    void step(sim::Turn& /*turn*/) const override {}
    [[nodiscard]] bool is_usable() const override {
        return true;
    }
    void use(sim::Turn& turn, sim::ObjectId /*who*/, sim::ObjectId /*with*/) const override {
        const sim::Value* rung = turn.get_value(turn.get_self(), "rung");
        const double* times = rung != nullptr ? std::get_if<double>(rung) : nullptr;
        turn.set_value(turn.get_self(), "rung", (times != nullptr ? *times : 0.0) + 1.0);
    }
};

// How a player who uses things some way off gets on: whether what they use
// is used at once for them, and then by the host; and how many times the
// host had something used that they asked to use `kTimes` times.
struct Rung {
    static constexpr int kTimes = 40;
    bool at_once = false;
    bool then = false;
    double times = 0.0;
    bool put_down = false;
};

Rung ring(const session::LagOptions& setup) {
    world::Level level = floor_level();
    constexpr std::uint64_t kLock = 7;
    put_lock(level, kLock);
    level.objects.push_back({
        .kind = "bell",
        .position = world::add_offset(level.start, {0.0F, 0.0F, 1.0F}),
        .values = {},
    });
    sim::Kinds kinds = game::load_kinds();
    kinds.emplace("bell", std::make_unique<Bell>());
    session::Server host(
        game::create_host(std::move(level), std::nullopt, nullptr, false, {}, std::move(kinds)));
    static_cast<void>(heard(host));
    Far far(host, setup);
    far.lag.get_link()->to_host.emplace_back(
        game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    const auto turns = [&](int count) {
        for (int tick = 0; tick < count; ++tick) {
            far.turn(host);
        }
    };
    turns(150);
    const auto found = [&](std::string_view kind) {
        const std::vector<sim::ObjectInfo> all = host.get_simulation().get_objects();
        const auto at = std::ranges::find(all, kind, &sim::ObjectInfo::kind);
        return at != all.end() ? at->id : 0;
    };
    const sim::ObjectId bell = found("bell");
    if (far.welcomes.size() != 1 || bell == 0 || far.ahead.get_simulation() == nullptr) {
        return {};
    }
    const sim::CharacterId who = far.welcomes.front().character;
    // The key first, while the client's rules are all the host's: it knows
    // no bell.
    Rung rung;
    far.turn(host, {{1, sim::Input{.use = found("key")}}});
    rung.at_once =
        holds(*far.ahead.get_simulation(), who, kLock) && lies(host.get_simulation(), kLock);
    turns(30);
    rung.then = holds(host.get_simulation(), who, kLock);
    for (int tick = 0; tick < Rung::kTimes * 7; ++tick) {
        far.turn(host, {{1, sim::Input{.use = tick % 7 == 0 ? bell : 0}}});
    }
    turns(60);
    const sim::Value* value = host.get_simulation().get_value(bell, "rung");
    const double* times = value != nullptr ? std::get_if<double>(value) : nullptr;
    rung.times = times != nullptr ? *times : 0.0;
    far.turn(host, {{1, sim::Input{.drop = found("key")}}});
    turns(30);
    rung.put_down = lies(host.get_simulation(), kLock);
    return rung;
}

// What a player asks to use is used once for each time they ask, however far
// off they are: not again when what they ask is sent again, or when the
// host hears nothing and has them go on as they were. Where much is lost,
// what they ask may be too, and is never had twice.
void checks_used_once() {
    const Rung far = ring({.delay = 4, .jitter = 0, .loss = 0.0F, .seed = 5});
    expect(far.at_once && far.then,
           "what a player uses is used at once for them, and then by the host");
    expect(far.times == Rung::kTimes, "and is used once for each time they ask");
    expect(far.put_down, "and what they put down lies where the host has it");
    const Rung lossy = ring({.delay = 4, .jitter = 2, .loss = 0.1F, .seed = 5});
    expect(lossy.times <= Rung::kTimes && lossy.times >= Rung::kTimes * 0.9,
           "and never more than once, over a way that loses and mixes up what is sent");
}

// A client three ticks from the host each way, by itself: what its player
// asks happens at once for it, and comes out just as the host takes it.
void checks_ahead_alone() {
    session::Server host(game::create_host(floor_level(), std::nullopt, nullptr, false));
    static_cast<void>(heard(host));
    Far far(host, {.delay = 3, .jitter = 0, .loss = 0.0F, .seed = 1});
    for (int tick = 0; tick < 20; ++tick) {
        far.turn(host);
    }
    far.lag.get_link()->to_host.emplace_back(
        game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    // It joins, and finds how far ahead it has to be.
    for (int tick = 0; tick < 100; ++tick) {
        far.turn(host);
    }
    expect(far.welcomes.size() == 1 && far.ahead.get_simulation() != nullptr,
           "a client some way off follows the host and has a player join");
    if (far.welcomes.empty() || far.ahead.get_simulation() == nullptr) {
        return;
    }
    const sim::CharacterId who = far.welcomes.front().character;
    const std::uint64_t ahead_by =
        far.ahead.get_stats().predicted - host.get_simulation().get_tick();
    expect(ahead_by >= 5 && ahead_by <= 8,
           "it keeps a little further ahead of the host than what it asks takes to get there");
    // What it asks is seen at once where it looks ahead, and not yet at
    // the host.
    const world::Position before = far.ahead.get_simulation()->get_character(who).feet;
    const world::Position hosts = host.get_simulation().get_character(who).feet;
    far.turn(host, {{1, {.move_x = 127}}});
    far.turn(host, {{1, {.move_x = 127}}});
    expect(world::get_offset(before, far.ahead.get_simulation()->get_character(who).feet).x >
                   0.02F &&
               apart(hosts, host.get_simulation().get_character(who).feet) < 0.001F,
           "what its player asks happens at once for the client, before the host has heard");
    const session::PredictionStats settled = far.ahead.get_stats();
    const std::uint64_t from = host.get_simulation().get_tick() + 1;
    for (int tick = 0; tick < 240; ++tick) {
        far.turn(host, {{1, round_square(tick, 40)}});
    }
    const session::PredictionStats after = far.ahead.get_stats();
    const Far::Alike alike = far.alike(from);
    expect(after.rollbacks == settled.rollbacks && after.mismatches == 0 && alike.all &&
               alike.ticks >= 230,
           "and with nobody else there every tick comes out as it was looked ahead to");
    expect(apart(hosts, host.get_simulation().get_character(who).feet) > 0.5F ||
               host.get_simulation().get_character(who).velocity.x != 0.0F,
           "and the host has its character do what was asked");
}

// A client whose way to the host is long, uneven and loses a fifth of what
// may be lost, with another player beside it at the host: it guesses wrong
// and goes back, and never comes apart from the host.
void checks_ahead_together() {
    session::Server host(game::create_host(floor_level(), std::nullopt, nullptr, false));
    static_cast<void>(heard(host));
    static_cast<void>(asked(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}}));
    Far far(host, {.delay = 2, .jitter = 2, .loss = 0.2F, .seed = 7});
    far.lag.get_link()->to_host.emplace_back(
        game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    for (int tick = 0; tick < 100; ++tick) {
        far.turn(host);
    }
    expect(far.welcomes.size() == 1, "a client with a poor way to the host has a player join");
    if (far.welcomes.empty()) {
        return;
    }
    const sim::CharacterId who = far.welcomes.front().character;
    const world::Position from = host.get_simulation().get_character(who).feet;
    float gone = 0.0F;
    for (int tick = 0; tick < 600; ++tick) {
        host.get_link()->to_host.emplace_back(
            session::Input{.seat = 1, .input = round_square(tick, 25)});
        far.turn(host, {{1, round_square(tick + 60, 30)}});
        gone = std::max(gone, apart(from, host.get_simulation().get_character(who).feet));
    }
    const session::PredictionStats busy = far.ahead.get_stats();
    // With a fifth of everything lost, a tick may be lost three or four
    // times over, each a round trip apart: it falls a second behind at the
    // worst, and not the two it would wait at.
    expect(busy.mismatches == 0 && busy.rollbacks > 10 && busy.repeated_ticks > busy.rollbacks &&
               gone > 1.5F && far.furthest < 90,
           "it goes back when another player does what it did not guess, and stays with the host");
    // Everyone stands still: what it looks ahead to is right again.
    for (int tick = 0; tick < 100; ++tick) {
        host.get_link()->to_host.emplace_back(session::Input{.seat = 1, .input = {}});
        far.turn(host, {{1, {}}});
    }
    const std::uint64_t quiet = host.get_simulation().get_tick() + 1;
    for (int tick = 0; tick < 60; ++tick) {
        host.get_link()->to_host.emplace_back(session::Input{.seat = 1, .input = {}});
        far.turn(host, {{1, {}}});
    }
    const Far::Alike alike = far.alike(quiet);
    expect(far.ahead.get_stats().mismatches == 0 && alike.all && alike.ticks >= 40,
           "and once all is still, it looks ahead to just what the host then takes");
    // The client is not heard from for eleven seconds: the host gives up
    // telling it. When it is back it asks to follow again, and goes on.
    for (int tick = 0; tick < 660; ++tick) {
        far.lag.advance();
        host.run_tick();
    }
    for (int tick = 0; tick < 200; ++tick) {
        host.get_link()->to_host.emplace_back(
            session::Input{.seat = 1, .input = round_square(tick, 25)});
        far.turn(host, {{1, {}}});
    }
    const session::PredictionStats again = far.ahead.get_stats();
    expect(again.mismatches == 0 && host.get_simulation().get_tick() - again.confirmed < 20 &&
               far.ahead.get_confirmed_simulation()->hash() != 0,
           "a client the host gave up telling follows again when it is back");
}

// A client all of whose dealings with the host go as bytes, as they do
// between two machines: everything a client asks and is told, in the first
// dungeon, which the client makes for itself from what the host says it is
// made from.
void checks_bytes() {
    const game::Recipe recipe = game::make_first_dungeon_recipe();
    std::optional<game::Level> made = game::make_level(recipe, {});
    expect(made.has_value(), "the first dungeon is made from its recipe");
    if (!made) {
        return;
    }
    session::Server host(
        game::create_host(std::move(made->level), std::nullopt, nullptr, false, recipe));
    static_cast<void>(heard(host));
    Far far(host, {.delay = 2, .jitter = 1, .loss = 0.1F, .seed = 5},
            std::make_unique<session::MessageReader>(""));
    std::deque<session::ClientMessage>& asks = far.lag.get_link()->to_host;
    asks.emplace_back(game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    for (int tick = 0; tick < 60; ++tick) {
        far.turn(host);
    }
    // The seat is taken; the characters are asked for; and a seat says who
    // it is to a host that keeps no accounts.
    asks.emplace_back(game::Join{.seat = 1, .character = 7, .name = {}});
    asks.emplace_back(game::ListCharacters{.seat = 1});
    asks.emplace_back(game::Login{.seat = 2, .name = "ann", .proof = {4, 5, 6}});
    // Another comes half way, as the character runs: how the
    // simulation stands then goes to it as bytes.
    std::unique_ptr<Far> late;
    for (int tick = 0; tick < 200; ++tick) {
        if (tick == 110) {
            late = std::make_unique<Far>(host,
                                         session::LagOptions{.delay = 1, .jitter = 0, .loss = 0.0F},
                                         std::make_unique<session::MessageReader>(""));
        }
        far.tick({{1, round_square(tick, 25)}});
        if (late) {
            late->tick();
        }
        host.run_tick();
    }
    expect(far.welcomes.size() == 1 && far.refusals == 1 && far.listed == 1 && far.denied == 1,
           "what a client asks and is told goes as bytes and is read back");
    expect(late->ahead.get_stats().mismatches == 0 && late->ahead.get_stats().confirmed > 240 &&
               late->lag.get_traffic().unreadable == 0,
           "one that comes while a character is running begins from bytes as the host stands");
    if (far.welcomes.empty()) {
        return;
    }
    // Flying, put somewhere, and gone.
    asks.emplace_back(game::SetMode{.seat = 1, .mode = sim::kFlying, .on = true});
    for (int tick = 0; tick < 30; ++tick) {
        far.turn(host, {{1, {.buttons = sim::kJump}}});
    }
    asks.emplace_back(game::MoveCharacter{.seat = 1, .feet = far.welcomes.front().start});
    for (int tick = 0; tick < 30; ++tick) {
        far.turn(host, {{1, {.move_x = 127}}});
    }
    asks.emplace_back(game::Leave{.seat = 1});
    for (int tick = 0; tick < 30; ++tick) {
        far.turn(host);
    }
    const session::PredictionStats stats = far.ahead.get_stats();
    const session::LaggedLink::Traffic& crossed = far.lag.get_traffic();
    expect(crossed.unreadable == 0 && crossed.messages > 1000 && stats.mismatches == 0 &&
               stats.confirmed > 300 && far.ahead.get_simulation() != nullptr &&
               far.ahead.get_simulation()->get_characters().empty(),
           "and a simulation fed only by bytes stands as the host's, tick for tick");
    // Something only a world tells of, there and back.
    session::MessageReader reading("");
    const session::HostMessage gone = game::SiteHidden{.number = 4};
    const std::optional<session::HostMessage> back = reading.decode(session::encode_message(gone));
    expect(back && std::holds_alternative<game::SiteHidden>(*back) &&
               std::get<game::SiteHidden>(*back).number == 4 && !reading.decode("not a record") &&
               !session::decode_client_message(session::encode_message(gone)) &&
               session::encode_message(session::HostMessage(game::WorldInfo{})).empty(),
           "what is not something asked or told is not read as one");
}

// A network made up of nothing: what one end sends another gets a tick or
// a few later, or never, as chance has it.
struct Wires {
    struct Crossing {
        std::uint64_t due = 0;
        net::Address from;
        std::string bytes;
    };

    // Of a thousand datagrams, how many are lost; and up to how many ticks
    // more than one each takes.
    std::uint64_t loss = 0;
    std::uint64_t jitter = 0;
    std::uint64_t now = 0;
    // The same chances every time it is run.
    chance::Stream chance{21};
    std::map<net::Address, std::deque<Crossing>> crossing;
};

class End final : public net::Datagrams {
public:
    End(Wires& wires, const net::Address& at) : wires_(wires), at_(at) {}

    void send(const net::Address& to, std::string_view bytes) override {
        if (wires_.chance.get_next() % 1000 < wires_.loss) {
            return;
        }
        const std::uint64_t more =
            wires_.jitter > 0 ? wires_.chance.get_next() % (wires_.jitter + 1) : 0;
        wires_.crossing[to].push_back(
            {.due = wires_.now + 1 + more, .from = at_, .bytes = std::string(bytes)});
    }

    [[nodiscard]] std::optional<std::pair<net::Address, std::string>> receive() override {
        std::deque<Wires::Crossing>& coming = wires_.crossing[at_];
        const auto due = std::ranges::find_if(
            coming, [&](const Wires::Crossing& each) { return each.due <= wires_.now; });
        if (due == coming.end()) {
            return std::nullopt;
        }
        std::pair<net::Address, std::string> come(due->from, std::move(due->bytes));
        coming.erase(due);
        return come;
    }

private:
    Wires& wires_;
    net::Address at_;
};

// A client on another machine, as far as anything here can tell: all it
// has of the host comes over the transport.
struct Elsewhere {
    Elsewhere(Wires& wires, const net::Address& at, const net::Address& host)
        : joining(std::make_unique<End>(wires, at), host, "", at.ip,
                  net::make_key_pair(net::generate_random_key())),
          ahead(joining.get_link()) {}

    void tick(const std::map<session::Seat, sim::Input>& asked = {}) {
        joining.receive();
        for (const session::HostMessage& told : ahead.receive_messages()) {
            if (const auto* welcome = std::get_if<game::Welcome>(&told)) {
                welcomes.push_back(*welcome);
            }
        }
        ahead.run_tick(asked);
        joining.send();
    }

    session::ClientTransport joining;
    session::Predictor ahead;
    std::vector<game::Welcome> welcomes;
};

// Two clients on other machines and a host, with the transport between
// them over a network that loses a tenth and is uneven: each plays, sees
// the other, and stays with the host; and one that goes is gone.
void checks_transport() {
    const game::Recipe recipe = game::make_first_dungeon_recipe();
    std::optional<game::Level> made = game::make_level(recipe, {});
    if (!made) {
        expect(false, "the first dungeon is made, for clients on other machines");
        return;
    }
    session::Server host(
        game::create_host(std::move(made->level), std::nullopt, nullptr, false, recipe));
    Wires wires;
    const net::Address host_at{.ip = 1, .port = session::kPort};
    session::HostTransport hosting(host, std::make_unique<End>(wires, host_at), 9,
                                   net::make_key_pair(net::generate_random_key()));
    Elsewhere one(wires, {.ip = 2, .port = 5}, host_at);
    Elsewhere two(wires, {.ip = 3, .port = 5}, host_at);
    bool two_there = true;
    const auto turn = [&](const sim::Input& first, const sim::Input& second) {
        wires.now += 1;
        one.tick({{1, first}});
        if (two_there) {
            two.tick({{1, second}});
        }
        hosting.receive();
        host.run_tick();
        hosting.send();
    };
    wires.loss = 100;
    wires.jitter = 2;
    one.joining.get_link()->to_host.emplace_back(
        game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    two.joining.get_link()->to_host.emplace_back(
        game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    for (int tick = 0; tick < 500; ++tick) {
        turn(round_square(tick, 25), round_square(tick + 40, 30));
    }
    const session::PredictionStats first = one.ahead.get_stats();
    const session::PredictionStats second = two.ahead.get_stats();
    expect(one.welcomes.size() == 1 && two.welcomes.size() == 1 && host.count_players() == 2 &&
               hosting.count_clients() == 2,
           "two clients find a host over the transport, and a player of each joins");
    expect(first.mismatches == 0 && second.mismatches == 0 && first.confirmed > 400 &&
               second.confirmed > 400 && first.rollbacks > 0 &&
               one.joining.count_unreadable() == 0 && two.joining.count_unreadable() == 0 &&
               one.ahead.get_simulation() != nullptr &&
               one.ahead.get_simulation()->get_characters().size() == 2,
           "each has the other's character in its own simulation, and stays with the host");
    // The first is not heard from for four seconds, and comes back: it
    // has every tick it missed within two more.
    for (int tick = 0; tick < 240; ++tick) {
        wires.now += 1;
        two.tick({{1, round_square(tick, 30)}});
        hosting.receive();
        host.run_tick();
        hosting.send();
    }
    for (int tick = 0; tick < 120; ++tick) {
        turn(round_square(tick, 25), round_square(tick + 40, 30));
    }
    expect(one.ahead.get_stats().mismatches == 0 &&
               host.get_simulation().get_tick() - one.ahead.get_stats().confirmed < 20,
           "a client not heard from for a few seconds catches up when it is back");
    // The second's machine is gone: ten seconds on, so are its players.
    two_there = false;
    for (int tick = 0; tick < 700; ++tick) {
        turn(round_square(tick, 25), {});
    }
    expect(host.count_players() == 1 && hosting.count_clients() == 1 &&
               one.ahead.get_stats().mismatches == 0 &&
               one.ahead.get_simulation()->get_characters().size() == 1,
           "a client that goes has its players leave, and the other sees them go");
}

// A character that flies is out of the world until it is put down.
void checks_flying() {
    session::Server host(game::create_host(floor_level(), std::nullopt, nullptr, false));
    Follower follower(host);
    static_cast<void>(heard(host));
    const Heard first = asked(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    const Heard second = asked(host, game::Join{.seat = 2, .character = std::nullopt, .name = {}});
    if (first.welcomes.empty() || second.welcomes.empty()) {
        expect(false, "two players join a level, for one to fly");
        return;
    }
    const sim::CharacterId walker = first.welcomes.front().character;
    const sim::CharacterId flier = second.welcomes.front().character;
    const sim::Simulation& simulation = host.get_simulation();
    const world::Position from = simulation.get_character(walker).feet;
    const world::Position stood = simulation.get_character(flier).feet;
    // The second stood 1.2 m east of the first, which walks east through
    // where it was.
    // It flies where it stands, the first walking through it, and then goes
    // up for a second.
    static_cast<void>(asked(host, game::SetMode{.seat = 2, .mode = sim::kFlying, .on = true}));
    for (int tick = 0; tick < 60; ++tick) {
        host.get_link()->to_host.emplace_back(session::Input{.seat = 1, .input = {.move_x = 127}});
        host.run_tick();
    }
    expect(world::get_offset(from, simulation.get_character(walker).feet).x > 3.0F &&
               apart(simulation.get_character(flier).feet, stood) < 0.01F,
           "a character that is flying is in nobody's way, and nothing pulls it down");
    for (int tick = 0; tick < 60; ++tick) {
        host.get_link()->to_host.emplace_back(
            session::Input{.seat = 2, .input = {.buttons = sim::kJump}});
        host.run_tick();
    }
    const float risen = world::get_offset(stood, simulation.get_character(flier).feet).y;
    expect(std::abs(risen - sim::kFlySpeed) < 0.5F && follower.in_step(host),
           "it goes up as it is asked, at the speed of flying, and one that follows has it so");
    static_cast<void>(asked(host, game::SetMode{.seat = 2, .mode = sim::kFlying, .on = false}));
    // It goes on up for a moment, as fast as it was going, and comes down.
    for (int tick = 0; tick < 240; ++tick) {
        host.run_tick();
    }
    expect(std::abs(world::get_offset(stood, simulation.get_character(flier).feet).y) < 0.1F &&
               follower.in_step(host),
           "and no longer flying it falls to the ground, as anything does");
    const world::Position down = world::add_offset(stood, {0.0F, 0.0F, 3.0F});
    static_cast<void>(asked(host, game::MoveCharacter{.seat = 2, .feet = down}));
    expect(apart(simulation.get_character(flier).feet, down) < 0.01F,
           "a character is in the world where it is put");
    host.run_tick();
    expect(follower.in_step(host) && follower.ticks == 361,
           "and one that follows has it there as the host does");
}

// How many ways of looking at the world a client has been told of, which
// are taken off its link with all else it was told.
std::size_t looks_told(session::Link& link) {
    std::size_t looks = 0;
    for (; !link.to_client.empty(); link.to_client.pop_front()) {
        const session::HostMessage& each = link.to_client.front();
        if (const auto* began = std::get_if<session::FollowStarted>(&each)) {
            looks += began->looks.size();
        } else if (const auto* ticked = std::get_if<session::TickUpdate>(&each)) {
            looks += ticked->looks.size();
        }
    }
    return looks;
}

// How a player looks at the world is not in the simulation: the host only
// passes it on, with the tick after it changes, to the clients that hold
// the part of the simulation the player's character is in; and a player
// who leaves is told that they have.
void checks_looks() {
    session::Server host(game::create_host(floor_level(), std::nullopt, nullptr, false));
    static_cast<void>(heard(host));
    const Heard in = asked(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    if (in.welcomes.empty()) {
        expect(false, "a player joins a level, to look at it");
        return;
    }
    const world::Position at =
        host.get_simulation().get_character(in.welcomes.front().character).feet;
    const world::Position eye = world::add_offset(at, {1.2345F, 2.5F, -4.0F});
    expect(apart(game::get_position(game::make_spot(eye)), eye) < 0.004F,
           "a spot is where it was to within a 256th of a metre each way");
    game::Look look{
        .eye = game::make_spot(eye),
        .aim = game::make_spot(at),
        .extra_fov = 120,
        .behind_portal = false,
        .jumped = true,
    };
    static_cast<void>(asked(host, session::LookUpdate{.seat = 1, .look = look}));
    host.run_tick();
    // The player's own client begins to follow, and is told how its
    // player looks; then nothing more of it until it changes. Another
    // client, with a player of its own beside the first, is told as much
    // once its player is in.
    host.get_link()->to_host.emplace_back(session::Follow{.resend = false});
    const std::shared_ptr<session::Link> other = host.connect();
    other->to_host.emplace_back(session::Follow{.resend = false});
    other->to_host.emplace_back(game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    host.run_tick();
    std::vector<session::CharacterLook> began;
    std::size_t others = 0;
    session::MessageReader reading("");
    bool as_bytes = true;
    const auto take = [&] {
        others += looks_told(*other);
        std::vector<session::CharacterLook> looks;
        std::deque<session::HostMessage>& told = sorted(host.get_link()).following;
        for (; !told.empty(); told.pop_front()) {
            const session::HostMessage& each = told.front();
            if (const auto* start = std::get_if<session::FollowStarted>(&each)) {
                began = start->looks;
            } else if (const auto* ticked = std::get_if<session::TickUpdate>(&each)) {
                looks.insert(looks.end(), ticked->looks.begin(), ticked->looks.end());
                // And it crosses as bytes whole.
                const std::optional<session::HostMessage> back =
                    reading.decode(session::encode_message(each));
                const auto* read = back ? std::get_if<session::TickUpdate>(&*back) : nullptr;
                as_bytes =
                    as_bytes && read != nullptr && read->looks.size() == ticked->looks.size();
                for (std::size_t i = 0; as_bytes && i < read->looks.size(); ++i) {
                    as_bytes = read->looks[i].look == ticked->looks[i].look;
                }
            }
        }
        return looks;
    };
    const std::size_t since = take().size();
    expect(began.size() == 1 && began.front().character == in.welcomes.front().character &&
               began.front().look == look && since == 0,
           "a client that begins to follow is told how the players it holds look, and no "
           "more until it changes");
    look.aim = game::make_spot(world::add_offset(at, {0.5F, 0.0F, 0.0F}));
    look.jumped = false;
    const std::uint64_t hash = host.get_simulation().hash();
    static_cast<void>(asked(host, session::LookUpdate{.seat = 1, .look = look}));
    expect(host.get_simulation().hash() == hash, "how a player looks changes nothing in the world");
    host.run_tick();
    const std::vector<session::CharacterLook> changed = take();
    host.run_tick();
    expect(changed.size() == 1 && changed.front().look == look && take().empty() && as_bytes,
           "a look that changes is passed on with the next tick, once, and crosses as bytes");
    expect(host.count_players() == 2 && others == 2,
           "and a client whose player is by another's is told how that one looks, as it comes "
           "to hold it and as it changes");
    const Heard gone = asked(host, game::Leave{.seat = 1});
    const Heard nobody = asked(host, game::Leave{.seat = 1});
    expect(gone.left.size() == 1 && gone.left.front().seat == 1 && nobody.left.empty(),
           "a player who leaves is told they have, and a seat with nobody in it is not");
}

// A level on its own: every player is new, and each has its own seat,
// character and input.
void checks_level() {
    session::Server host(game::create_host(floor_level(), std::nullopt, nullptr, false));
    Follower early(host);
    expect(heard(host).worlds == 1, "the host tells the world first");
    const Heard first = asked(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    const Heard second = asked(host, game::Join{.seat = 2, .character = std::nullopt, .name = {}});
    expect(first.welcomes.size() == 1 && second.welcomes.size() == 1 &&
               first.welcomes.front().number == 1 && second.welcomes.front().number == 2 &&
               first.welcomes.front().seat == 1 && second.welcomes.front().seat == 2 &&
               first.welcomes.front().character != second.welcomes.front().character,
           "two players join, each a new character with a seat and a number of its own");
    if (first.welcomes.empty() || second.welcomes.empty()) {
        return;
    }
    const sim::CharacterId walker = first.welcomes.front().character;
    const sim::CharacterId stander = second.welcomes.front().character;
    expect(
        asked(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}}).refused.size() ==
                1 &&
            asked(host, game::Join{.seat = 3, .character = 2, .name = {}}).refused.size() == 1 &&
            host.count_players() == 2,
        "a seat with a player in it, and a character by number where none is kept, are "
        "refused");

    // They start 1.2 m apart. The first walks east into the second, which
    // stands; then the second walks on east and the first stands.
    const world::Position stood = host.get_simulation().get_character(stander).feet;
    for (int tick = 0; tick < 90; ++tick) {
        host.get_link()->to_host.emplace_back(session::Input{.seat = 1, .input = {.move_x = 127}});
        host.run_tick();
    }
    const float short_of =
        world::get_offset(host.get_simulation().get_character(walker).feet, stood).x;
    expect(short_of > (2.0F * sim::kCharacterRadius) - 0.01F && short_of < 0.9F &&
               apart(stood, host.get_simulation().get_character(stander).feet) < 0.01F,
           "each character is asked for what its own player asks, and one stops another");
    // Another client comes when things are well under way.
    Follower late(host, true);
    const world::Position waited = host.get_simulation().get_character(walker).feet;
    for (int tick = 0; tick < 60; ++tick) {
        host.get_link()->to_host.emplace_back(session::Input{.seat = 2, .input = {.move_x = 127}});
        host.run_tick();
    }
    // The first had been pushing on: it comes to rest within half a metre.
    expect(world::get_offset(stood, host.get_simulation().get_character(stander).feet).x > 4.0F &&
               apart(waited, host.get_simulation().get_character(walker).feet) < 0.5F,
           "and one that is asked for nothing comes to rest");
    static_cast<void>(asked(host, game::Leave{.seat = 1}));
    expect(host.count_players() == 1 &&
               asked(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}})
                       .welcomes.size() == 1,
           "a player who leaves is gone, and their seat can be had again");
    // What no client of ours asks is not done: a number nothing could be
    // kept under, and somewhere that is nowhere.
    const sim::CharacterId back = host.get_simulation().get_characters().front();
    const world::Position stands = host.get_simulation().get_character(back).feet;
    world::Position nowhere = stands;
    nowhere.offset.x = std::numeric_limits<float>::quiet_NaN();
    const std::size_t before = host.count_players();
    expect(asked(host, game::Join{.seat = 7, .character = ~std::uint64_t{0}, .name = {}})
                       .refused.size() == 1 &&
               asked(host, game::Join{.seat = 7, .character = 0, .name = {}}).refused.size() == 1 &&
               host.count_players() == before,
           "a player is not let in as a character with a number nothing is kept under");
    static_cast<void>(asked(host, game::MoveCharacter{.seat = 1, .feet = nowhere}));
    static_cast<void>(asked(host, game::MoveCharacter{.seat = 2, .feet = nowhere}));
    expect(apart(stands, host.get_simulation().get_character(back).feet) < 0.001F,
           "and a character is not put somewhere that is nowhere");
    host.run_tick();
    expect(early.in_step(host) && late.in_step(host) && early.ticks == 151 && late.ticks == 61,
           "a simulation given only what the host tells stands as the host's, tick for tick");
}

// A world that is kept, on the level land of a map.
// What a client that is not the host's own has been told, taken off its
// link: its welcomes and refusals, the characters it was listed, and what
// was said of who it is.
struct Answered {
    std::vector<game::Welcome> welcomes;
    int refused = 0;
    std::string why;
    std::optional<std::vector<game::CharacterInfo>> listed;
    std::optional<game::LoginAccepted> logged_in;
    int denied = 0;
    int waits = 0;
    std::optional<game::AccountsInfo> accounts;
};

Answered ask(session::Server& host, session::Link& link, std::vector<session::ClientMessage> asks) {
    for (session::ClientMessage& each : asks) {
        link.to_host.push_back(std::move(each));
    }
    host.receive_messages();
    Answered all;
    for (; !link.to_client.empty(); link.to_client.pop_front()) {
        const session::HostMessage& each = link.to_client.front();
        if (const auto* welcome = std::get_if<game::Welcome>(&each)) {
            all.welcomes.push_back(*welcome);
        } else if (const auto* no = std::get_if<game::JoinRefused>(&each)) {
            all.refused += 1;
            all.why = no->reason;
        } else if (const auto* list = std::get_if<game::CharacterList>(&each)) {
            all.listed = list->characters;
        } else if (const auto* in = std::get_if<game::LoginAccepted>(&each)) {
            all.logged_in = *in;
        } else if (const auto* denied = std::get_if<game::LoginDenied>(&each)) {
            all.denied += 1;
            all.waits += denied->wait ? 1 : 0;
        } else if (const auto* accounts = std::get_if<game::AccountsInfo>(&each)) {
            all.accounts = *accounts;
        }
    }
    return all;
}

// A world whose host stopped before it kept anything of its own is still
// that world when it is opened again.
void checks_begun(const std::shared_ptr<const land::MapLand>& map,
                  const std::filesystem::path& keep) {
    const game::WorldSetup setup = {
        .start = std::nullopt,
        .save_folder = keep,
        .block = 4,
        .levels = 11,
    };
    account::Realm realm{};
    if (const std::optional<game::OpenedWorld> begun = game::open_world(*map, setup)) {
        realm = begun->state.realm;
    }
    const std::optional<game::OpenedWorld> again = game::open_world(*map, setup);
    expect(again && again->state.realm == realm, "a world only begun is the same one again");
}

// A host that keeps a world keeps accounts in it: every seat says who it is
// before its player is let in, and then has its own account's characters
// and no others.
void checks_accounts(const std::shared_ptr<const land::MapLand>& map,
                     const std::filesystem::path& keep) {
    const game::WorldSetup setup = {
        .start = std::nullopt,
        .save_folder = keep,
        .block = 4,
        .levels = 11,
    };
    account::Realm realm{};
    account::Proof ann{};
    std::uint64_t anns = 0;
    {
        std::optional<game::OpenedWorld> opened = game::open_world(*map, setup);
        if (!opened) {
            expect(false, "a world is begun, to keep accounts in");
            return;
        }
        session::Server host(
            game::create_host(std::move(opened->level), std::move(opened->state), map, false));
        const std::shared_ptr<session::Link> one = host.connect();
        const std::shared_ptr<session::Link> two = host.connect();
        const Answered first = ask(host, *one, {});
        expect(first.accounts && first.accounts->enabled &&
                   ask(host, *host.get_link(), {}).accounts.value_or(game::AccountsInfo()).enabled,
               "a host that keeps a world tells every client that it keeps accounts");
        if (!first.accounts) {
            return;
        }
        realm = first.accounts->realm;
        const Answered early = ask(host, *one,
                                   {
                                       game::ListCharacters{.seat = 1},
                                       game::Join{.seat = 1, .character = {}, .name = "Ann"},
                                   });
        expect(early.refused == 1 && early.listed && early.listed->empty() &&
                   host.count_players() == 0,
               "a seat that has not said who it is has no characters and is not let in");
        // To a client the realm is the host's with the key the host showed:
        // one that says the same realm and shows another key is another.
        const account::HostKey here{1};
        const account::HostKey there{2};
        expect(account::make_client_realm(realm, here) == account::make_client_realm(realm, here) &&
                   account::make_client_realm(realm, here) !=
                       account::make_client_realm(realm, there) &&
                   account::make_client_realm(realm, here) != realm,
               "a realm is another to a client for each key a host shows");
        ann = account::make_proof(realm, "ann", "a password of ann's");
        // The host makes nothing of a proof but to know it again.
        const account::Proof bob{7, 7, 7};
        const Answered made =
            ask(host, *one, {game::Login{.seat = 1, .name = "Ann", .proof = ann}});
        expect(made.logged_in && made.logged_in->name == "ann" && made.logged_in->seat == 1 &&
                   ask(host, *two, {game::Login{.seat = 1, .name = "x", .proof = bob}}).denied == 1,
               "a name the host has not heard is a new account, and what is no name is refused");
        const Answered joined = ask(host, *one,
                                    {
                                        game::Join{.seat = 1, .character = {}, .name = "Ann"},
                                        game::ListCharacters{.seat = 1},
                                    });
        expect(joined.welcomes.size() == 1 && joined.listed && joined.listed->size() == 1 &&
                   joined.listed->front().name == "Ann",
               "an account's player joins as a new character, which is the account's");
        if (joined.welcomes.empty()) {
            return;
        }
        anns = joined.welcomes.front().number;
        const Answered other =
            ask(host, *two, {game::Login{.seat = 1, .name = "bob", .proof = bob}});
        const Answered kept_out = ask(host, *two,
                                      {
                                          game::ListCharacters{.seat = 1},
                                          game::Join{.seat = 1, .character = anns, .name = {}},
                                      });
        expect(other.logged_in && kept_out.refused == 1 && kept_out.listed &&
                   kept_out.listed->empty() &&
                   ask(host, *two, {game::Join{.seat = 1, .character = {}, .name = "ANN"}}).why ==
                       game::JoinRefused::kNameTaken,
               "another account neither sees that character, nor may play it, nor may have "
               "one of that name");
        // A second player on the first's machine has an account of their
        // own, and their character is theirs wherever they play next.
        const Answered beside = ask(host, *one,
                                    {
                                        game::Login{.seat = 2, .name = "bob", .proof = bob},
                                        game::Join{.seat = 2, .character = {}, .name = "Bo"},
                                        game::ListCharacters{.seat = 2},
                                    });
        const Answered anns_still = ask(host, *one, {game::ListCharacters{.seat = 1}});
        const Answered from_home = ask(host, *two, {game::ListCharacters{.seat = 1}});
        expect(beside.logged_in && beside.welcomes.size() == 1 && beside.listed &&
                   beside.listed->size() == 1 && beside.listed->front().name == "Bo" &&
                   anns_still.listed && anns_still.listed->size() == 1 && from_home.listed &&
                   from_home.listed->size() == 1 && from_home.listed->front().in_use,
               "two seats of one client are each an account's own, and a character made in "
               "one is its account's on any client");
        const account::Proof wrong{9};
        expect(
            ask(host, *one, {game::Login{.seat = 2, .name = "ann", .proof = ann}}).denied == 1 &&
                ask(host, *one, {game::Login{.seat = 3, .name = "bob", .proof = wrong}}).denied ==
                    1 &&
                ask(host, *one, {game::ListCharacters{.seat = 2}}).listed.value_or({}).size() == 1,
            "a seat someone is playing in is not made another account's");
        // A seat that said who it was and then left, with nobody in it, is
        // nobody's again.
        const Answered sat = ask(host, *one,
                                 {
                                     game::Login{.seat = 3, .name = "bob", .proof = bob},
                                     game::ListCharacters{.seat = 3},
                                 });
        const Answered gone = ask(host, *one,
                                  {
                                      game::Leave{.seat = 3},
                                      game::ListCharacters{.seat = 3},
                                      game::Join{.seat = 3, .character = {}, .name = "Dee"},
                                  });
        expect(sat.logged_in && sat.listed && sat.listed->size() == 1 && gone.listed &&
                   gone.listed->empty() && gone.refused == 1,
               "a seat that leaves before anyone plays in it is forgotten too");
        // Flying is for whoever runs the host: an account not let to is
        // left on the ground.
        const sim::CharacterId who = joined.welcomes.front().character;
        static_cast<void>(
            ask(host, *one, {game::SetMode{.seat = 1, .mode = sim::kFlying, .on = true}}));
        expect(host.get_simulation().get_character(who).modes == 0,
               "an account that is not let to fly does not");
        // Whoever runs the host says who they are like anyone, and may.
        const Answered own = ask(host, *host.get_link(),
                                 {
                                     game::Join{.seat = 1, .character = {}, .name = "Cat"},
                                     game::Login{.seat = 1, .name = "cat", .proof = {3}},
                                     game::Join{.seat = 1, .character = {}, .name = "Cat"},
                                     game::SetMode{.seat = 1, .mode = sim::kFlying, .on = true},
                                 });
        expect(own.refused == 1 && own.logged_in && own.welcomes.size() == 1 &&
                   host.get_simulation().get_character(own.welcomes.front().character).modes ==
                       sim::kFlying,
               "a player of the host's own client says who they are too, and may fly");
        host.run_tick();
    }
    // The world again: the account is as it was kept, and its password is
    // the one it was made with.
    std::optional<game::OpenedWorld> again = game::open_world(*map, setup);
    if (!again) {
        expect(false, "the world with accounts in it is opened again");
        return;
    }
    // Let to fly, as the store tool would have it.
    account::Account kept;
    const std::optional<std::string> bytes = again->state.store->get(account::make_key("ann"));
    const std::optional<record::Value> value = bytes ? record::read_cbor(*bytes) : std::nullopt;
    expect(value && record::read_value(*value, kept) && kept.characters == std::vector{anns} &&
               again->state.realm == realm,
           "an account is kept with the world, with its characters, and the world's realm is");
    kept.flags.emplace_back(account::kAdmin);
    store::Batch batch;
    batch.put(account::make_key("ann"), record::write_cbor(record::make_value(kept)));
    again->state.store->write(std::move(batch));
    session::Server host(
        game::create_host(std::move(again->level), std::move(again->state), map, false));
    const std::shared_ptr<session::Link> link = host.connect();
    const account::Proof wrong = account::make_proof(realm, "ann", "not the password");
    const Answered denied =
        ask(host, *link, {game::Login{.seat = 1, .name = "ann", .proof = wrong}});
    const Answered back =
        ask(host, *link,
            {game::Login{.seat = 1, .name = "ann", .proof = ann}, game::ListCharacters{.seat = 1}});
    expect(denied.denied == 1 && !denied.logged_in && back.logged_in && back.listed &&
               back.listed->size() == 1 && back.listed->front().number == anns &&
               back.logged_in->flags == std::vector<std::string>{"admin"},
           "the account is had again only with the proof of its password");
    const Answered joined =
        ask(host, *link, {game::Join{.seat = 1, .character = anns, .name = {}}});
    if (joined.welcomes.empty()) {
        expect(false, "an account's player joins as its kept character");
        return;
    }
    const sim::CharacterId who = joined.welcomes.front().character;
    static_cast<void>(
        ask(host, *link, {game::SetMode{.seat = 1, .mode = sim::kFlying, .on = true}}));
    expect(host.get_simulation().get_character(who).modes == sim::kFlying,
           "and an account that is let to fly does");
    // Guessing is slow, over however many connections: after a second
    // wrong proof none is looked at for a second, not even the right one
    // from somewhere else; and then the right one is.
    const std::shared_ptr<session::Link> guesser = host.connect();
    const std::shared_ptr<session::Link> owner = host.connect();
    const game::Login guess{.seat = 2, .name = "ann", .proof = wrong};
    const game::Login right{.seat = 2, .name = "ann", .proof = ann};
    const Answered twice = ask(host, *guesser, {guess, guess});
    const Answered third = ask(host, *guesser, {guess});
    const Answered early = ask(host, *owner, {right});
    for (int tick = 0; tick < 60; ++tick) {
        host.run_tick();
    }
    const Answered later = ask(host, *owner, {right});
    expect(twice.denied == 2 && twice.waits == 0 && third.waits == 1 && early.waits == 1 &&
               !early.logged_in && later.logged_in,
           "guessing at an account is slow, whoever guesses, and the right password is taken "
           "once the wait is over");
}

// The objects of a simulation that lie somewhere, and those a store keeps
// by the column they are over, each as text: its id and its kind.
std::vector<std::string> objects_of(const sim::Simulation& simulation) {
    std::vector<std::string> objects;
    for (const sim::ObjectInfo& object : simulation.get_objects()) {
        if (object.owner == 0) {
            objects.push_back(std::format("{} {} ", object.id, object.kind));
        }
    }
    return objects;
}

std::vector<std::string> kept_objects(store::Store& store) {
    std::vector<std::string> objects;
    store.scan("column/", [&](std::string_view, std::string_view bytes) {
        sim::ColumnContents column;
        const std::optional<record::Value> value = record::read_cbor(bytes);
        if (value && record::read_value(*value, column)) {
            for (const sim::Object& object : column.objects) {
                objects.push_back(std::format("{} {} ", object.id, object.kind));
            }
        }
        return true;
    });
    std::ranges::sort(objects);
    return objects;
}

// A key that a player's character holds, kept as the host keeps what a
// character holds: beside its player.
void keep_held(store::Store& store, sim::CharacterId holder) {
    const sim::Object key = {
        .id = sim::ObjectId{1} << 62U,
        .kind = "key",
        .owner = holder,
        .position = {},
        .values = {{"lock", 9.0}},
        .velocity = {},
    };
    store::Batch batch;
    batch.put(std::format("holding/{:010}", holder),
              record::write_cbor(record::make_value(std::vector<sim::Object>{key})));
    store.write(std::move(batch));
}

// A world opened again has what the host kept as it went: its account and
// characters, each character where it was left, and its objects, which are
// kept by the column they are over and are in the simulation only while
// someone is near. What a character holds is kept with its player: it is
// in the world only while the character is.
void checks_world_again(const std::shared_ptr<const land::MapLand>& map,
                        const game::WorldSetup& setup, game::OpenedWorld again,
                        const std::vector<std::string>& left_objects,
                        const world::Position& left_at) {
    constexpr sim::CharacterId kHolder = 2;
    keep_held(*again.state.store, kHolder);
    {
        session::Server host(
            game::create_host(std::move(again.level), std::move(again.state), map, false));
        Follower follower(host);
        expect(host.get_simulation().get_objects().empty(),
               "nothing of a world that is opened is in its simulation until someone is in it");
        const std::vector<game::CharacterInfo> kept =
            logs_in(host, 1, "ann") ? listed(host, 1) : std::vector<game::CharacterInfo>();
        expect(kept.size() == 3 && kept.at(0).name == "Ann" && kept.at(1).number == 2 &&
                   kept.at(2).name == "Cy O'Dell" && !kept.at(0).in_use &&
                   kept.at(1).seconds_played >= 6,
               "and its account and its characters are there, by name, none of them being "
               "played");
        const Heard back = asked(host, game::Join{.seat = 1, .character = kHolder, .name = {}});
        expect(
            back.welcomes.size() == 1 &&
                apart(left_at,
                      host.get_simulation().get_character(back.welcomes.front().character).feet) <
                    0.5F,
            "one of them comes back where the host left them");
        host.run_tick();
        host.run_tick();
        const std::vector<std::string> near = objects_of(host.get_simulation());
        expect(host.get_simulation().get_held_objects(kHolder).size() == 1 && !near.empty() &&
                   std::ranges::includes(left_objects, near),
               "holding what was kept for it, with the objects that were left near it there");
        expect(follower.in_step(host) && follower.ticks == 2,
               "and one that follows is given what wakes, and stands as the host does");
        static_cast<void>(asked(host, game::Leave{.seat = 1}));
        host.run_tick();
        expect(host.get_simulation().get_objects().empty(),
               "when it leaves, what it holds goes with it and what was near it goes to rest");
    }
    // Opened once more: what it held was kept with its player, and the
    // objects of the world by their columns, none lost and none twice.
    std::optional<game::OpenedWorld> once_more = game::open_world(*map, setup);
    if (!once_more) {
        expect(false, "a world is opened a third time");
        return;
    }
    const bool same = kept_objects(*once_more->state.store) == left_objects;
    session::Server host(
        game::create_host(std::move(once_more->level), std::move(once_more->state), map, false));
    const bool in =
        logs_in(host, 1, "ann") &&
        asked(host, game::Join{.seat = 1, .character = kHolder, .name = {}}).welcomes.size() == 1;
    expect(same && in && host.get_simulation().get_held_objects(kHolder).size() == 1,
           "and what a character held when it left is kept with it, and the world's objects by "
           "their columns, as they were");
}

// A level is made only from a recipe that asks for what this build makes,
// and a site only from one that could have been found: both come from
// another machine, which could ask for anything.
void checks_recipes() {
    const auto made = [](const game::Recipe& recipe) {
        return game::make_level(recipe, "").has_value();
    };
    const auto world = [](std::int64_t east, std::int64_t block, std::int64_t levels) {
        game::Recipe recipe = game::make_world_recipe(true, game::kWorldStart, 4, 11);
        recipe.parameters.at(1) = east;
        recipe.parameters.at(3) = block;
        recipe.parameters.at(4) = levels;
        return recipe;
    };
    expect(made(game::make_generated_dungeon_recipe(3, world::Cell(4, 8, 4))) &&
               !made(game::make_generated_dungeon_recipe(3, world::Cell(100'000, 8, 4))) &&
               !made(game::make_generated_dungeon_recipe(3, world::Cell(4, 8, 100'000))) &&
               !made(game::make_generated_dungeon_recipe(3, world::Cell(4, 100, 4))) &&
               !made(game::make_trial_land_recipe(0)) &&
               !made(game::make_trial_land_recipe(100'000)),
           "a dungeon or a land of a size this build does not make is not made");
    expect(!made(world(0, 0, 11)) && !made(world(0, -4, 11)) && !made(world(0, 1'000'000, 11)) &&
               !made(world(0, 4, 0)) && !made(world(1'099'511'627'776, 4, 11)),
           "nor the land of a world with blocks of no size, or somewhere that is nowhere");
}

void checks_sites_sound(const places::Placement& placed) {
    const auto refused = [](const places::Placement& placement) {
        places::PlacedSites places;
        try {
            static_cast<void>(places.add(placement));
        } catch (const std::exception&) {
            return true;
        }
        return false;
    };
    places::Placement wide = placed;
    wide.site.envelope.size.x = 1'000'000;
    places::Placement far = placed;
    far.site.envelope.low.x = 2'000'000'000;
    places::Placement long_cut = placed;
    long_cut.site.cutting.length = 1'000'000;
    long_cut.site.cutting.wall_tops.assign(125'000, long_cut.site.cutting.ramp_top + 1);
    places::Placement towers = placed;
    // A copy of its first box: the tower is not read while it is filled.
    const world::Box storey = towers.site.tower.front();
    towers.site.tower.assign(1000, storey);
    expect(places::is_valid(placed.site) && !refused(placed) && refused(wide) && refused(far) &&
               refused(long_cut) && refused(towers),
           "a site that was placed is made again, and one that could not have been found is "
           "not made at all");
}

void checks_world(const std::shared_ptr<const land::MapLand>& map,
                  const std::filesystem::path& keep, const char* map_path) {
    const game::WorldSetup setup = {
        .start = std::nullopt,
        .save_folder = keep,
        .block = 4,
        .levels = 11,
    };
    world::Position left_at;
    const auto count_of = [](const std::vector<std::string>& objects, std::string_view kind) {
        return std::ranges::count_if(objects, [&](const std::string& object) {
            return object.find(std::format(" {} ", kind)) != std::string::npos;
        });
    };
    {
        std::optional<game::OpenedWorld> opened = game::open_world(*map, setup);
        expect(opened.has_value(), "a world is begun where none is kept");
        if (!opened) {
            return;
        }
        // What a client some way off is told goes as bytes: it makes the
        // land from the map for itself, and each site from how it was
        // placed.
        session::Server host(game::create_host(
            std::move(opened->level), std::move(opened->state), map, false,
            game::make_world_recipe(true, game::kWorldStart, setup.block, setup.levels)));
        Follower early(host);
        Far far(host, {.delay = 2, .jitter = 1, .loss = 0.1F, .seed = 3},
                std::make_unique<session::MessageReader>(map_path));
        far.tick();
        static_cast<void>(heard(host));
        // Every seat says whose it is: here, all the one account's.
        expect(asked(host, game::Join{.seat = 1, .character = {}, .name = "Ann"}).refused.size() ==
                       1 &&
                   logs_in(host, 1, "ann") && logs_in(host, 2, "ann"),
               "a seat of the host's own client says who it is before it is let in");
        const Heard first = asked(host, game::Join{.seat = 1, .character = {}, .name = "Ann"});
        expect(first.welcomes.size() == 1 && first.welcomes.front().number == 1 &&
                   first.welcomes.front().name == "Ann" && first.placed == 2,
               "the first player is a new character with the name asked for, with two sites "
               "placed near");
        const Heard second = asked(host, game::Join{.seat = 2, .character = {}, .name = "Bea"});
        expect(second.welcomes.size() == 1 && second.welcomes.front().number == 2 &&
                   second.placed == 0,
               "a second joins as a new character, and has the first's sites to do");
        if (first.welcomes.empty() || second.welcomes.empty()) {
            return;
        }
        const sim::CharacterId one = first.welcomes.front().character;
        const sim::CharacterId two = second.welcomes.front().character;
        const float beside = apart(host.get_simulation().get_character(one).feet,
                                   host.get_simulation().get_character(two).feet);
        expect(beside > 0.7F && beside < 2.0F, "and comes into the world beside the first");
        // The second walks off south for five seconds, and leaves.
        for (int tick = 0; tick < 300; ++tick) {
            host.get_link()->to_host.emplace_back(
                session::Input{.seat = 2, .input = {.move_z = 127}});
            far.tick();
            host.run_tick();
        }
        left_at = host.get_simulation().get_character(two).feet;
        // Another client comes, to a world with sites in it.
        Follower late(host, true);
        static_cast<void>(asked(host, game::Leave{.seat = 2}));
        const std::vector<game::CharacterInfo> all = listed(host, 1);
        expect(apart(left_at, host.get_simulation().get_character(one).feet) > 20.0F &&
                   all.size() == 2 && all.at(0).in_use && !all.at(1).in_use &&
                   all.at(1).seconds_played == 5 && all.at(1).name == "Bea",
               "one who leaves is listed as not playing, with how long they played");
        expect(asked(host, game::Join{.seat = 2, .character = 2, .name = {}}).refused.size() == 1,
               "and whoever sits where they sat has to say who they are");
        const Heard back = logs_in(host, 5, "ann")
                               ? asked(host, game::Join{.seat = 5, .character = 2, .name = {}})
                               : Heard();
        expect(
            back.welcomes.size() == 1 && back.welcomes.front().number == 2 &&
                back.welcomes.front().name == "Bea" &&
                apart(left_at,
                      host.get_simulation().get_character(back.welcomes.front().character).feet) <
                    0.01F,
            "and comes back as that character where they left, in whatever seat");
        const auto why = [&](const game::Join& join) {
            const Heard no = asked(host, join);
            return no.refused.size() == 1 ? no.refused.front().reason : std::string("let in");
        };
        expect(
            logs_in(host, 6, "ann") &&
                why({.seat = 6, .character = 1, .name = {}}) == game::JoinRefused::kPlaying &&
                why({.seat = 6, .character = 9, .name = {}}).empty() &&
                why({.seat = 6, .character = {}, .name = "ann"}) == game::JoinRefused::kNameTaken &&
                why({.seat = 6, .character = {}, .name = "bEA"}) == game::JoinRefused::kNameTaken &&
                why({.seat = 6, .character = {}, .name = "C3"}) == game::JoinRefused::kNoName &&
                why({.seat = 6, .character = {}, .name = ""}) == game::JoinRefused::kNoName &&
                asked(host, game::Join{.seat = 6, .character = {}, .name = " Cy O'Dell "})
                        .welcomes.size() == 1,
            "a character being played, one that is not the account's, a name another has "
            "and what is no name are refused, each for what it is; a new name is let in");
        for (int tick = 0; tick < 60; ++tick) {
            far.tick();
            host.run_tick();
        }
        const session::PredictionStats ahead = far.ahead.get_stats();
        // It has no player, and so holds none of the simulation, and is
        // told of no site.
        expect(ahead.mismatches == 0 && ahead.confirmed > 300 &&
                   ahead.predicted > ahead.confirmed && far.lag.get_traffic().unreadable == 0,
               "a client some way off with no player follows a world as sites are placed in "
               "it");
        expect(early.in_step(host) && late.in_step(host) && early.ticks == 360 && late.ticks == 60,
               "a simulation that follows a world stands as the host's does");
    }
    // Opened again: what the host kept as it went.
    std::optional<game::OpenedWorld> again = game::open_world(*map, setup);
    if (!again) {
        expect(false, "the world is opened again");
        return;
    }
    places::PlacedSites& kept_places = *again->state.places;
    const bool none_read = kept_places.get_sites().empty();
    const places::PlacedSite* kept_first = kept_places.find_or_load(1);
    expect(none_read && kept_first != nullptr && kept_places.find_or_load(2) != nullptr &&
               kept_places.get_sites().size() == 2,
           "no site is read as the world is opened again, and those placed are there when "
           "they are wanted");
    if (kept_first == nullptr) {
        return;
    }
    checks_sites_sound(kept_first->placement);
    bool taken = false;
    expect(!game::open_world(*map, setup, &taken) && taken,
           "a world that is open is not opened by another");
    // What it kept of its objects, by the column each is over.
    const std::vector<std::string> left_objects = kept_objects(*again->state.store);
    expect(count_of(left_objects, "baddie") == 3 && count_of(left_objects, "door") >= 2 &&
               count_of(left_objects, "key") == count_of(left_objects, "door"),
           "a world keeps a baddie for each new character, and the keys and doors of its sites");
    checks_world_again(map, setup, std::move(*again), left_objects, left_at);
}

// A client holds the parts of the simulation its own players' characters
// reach, and is told of nothing else.
void checks_parts(const std::shared_ptr<const land::MapLand>& map) {
    const game::WorldSetup setup = {
        .start = std::nullopt,
        .save_folder = std::nullopt,
        .block = 4,
        .levels = 11,
    };
    std::optional<game::OpenedWorld> opened = game::open_world(*map, setup);
    if (!opened) {
        expect(false, "a world that is not kept is begun");
        return;
    }
    // A portal a few metres east of the start, which leads three kilometres
    // east.
    const world::Position start = opened->level.start;
    const world::Position far_east = world::add_offset(start, {3000.0F, 0.0F, 0.0F});
    opened->level.portals.push_back({
        .position = world::add_offset(start, {8.0F, 0.0F, 0.0F}),
        .facing = 0,
        .to = far_east,
        .quarter_turns = 0,
    });
    session::Server host(
        game::create_host(std::move(opened->level), std::move(opened->state), map, false));
    // Two clients, each with one player and a simulation of its own; and
    // a third some way off, which looks ahead, whose player stays by the
    // start.
    Follower mine(host);
    Follower theirs(host.connect(true), true);
    Far far(host, {.delay = 2, .jitter = 1, .loss = 0.1F, .seed = 9});
    const Heard joined = asked(host, game::Join{.seat = 1, .character = {}, .name = "Ann"});
    theirs.link->to_host.emplace_back(game::Join{.seat = 1, .character = {}, .name = "Bea"});
    host.run_tick();
    const std::vector<sim::CharacterId> both = host.get_simulation().get_characters();
    if (joined.welcomes.size() != 1 || both.size() != 2) {
        expect(false, "two clients each have a player join a world");
        return;
    }
    const sim::CharacterId one = joined.welcomes.front().character;
    const sim::CharacterId two = both.front() == one ? both.back() : both.front();
    far.lag.get_link()->to_host.emplace_back(game::Join{.seat = 1, .character = {}, .name = "Cy"});
    const auto ticks = [&](int count, sim::Input input = {}) {
        for (int tick = 0; tick < count; ++tick) {
            host.get_link()->to_host.emplace_back(session::Input{.seat = 1, .input = input});
            far.tick();
            host.run_tick();
        }
    };
    const auto put = [&](const world::Position& feet) {
        theirs.link->to_host.emplace_back(game::MoveCharacter{.seat = 1, .feet = feet});
        ticks(2);
    };
    ticks(30);
    expect(far.welcomes.size() == 1 && mine.in_step(host) && theirs.in_step(host) &&
               mine.has(two) && theirs.has(one) && theirs.has_all(host),
           "clients whose players are together each have all of the simulation");

    // The second goes three kilometres west, where nothing leads.
    put(world::add_offset(start, {-3000.0F, 0.0F, 0.0F}));
    expect(mine.takes(host) && theirs.takes(host), "one of them is put far off");
    mine.asked_of.clear();
    theirs.asked_of.clear();
    // The first says how it looks at the world, as it goes.
    const game::Look look{
        .eye = game::make_spot(world::add_offset(start, {0.0F, 3.0F, -5.0F})),
        .aim = game::make_spot(start),
        .extra_fov = 0,
        .behind_portal = false,
        .jumped = false,
    };
    static_cast<void>(asked(host, session::LookUpdate{.seat = 1, .look = look}));
    ticks(60, {.move_z = 127});
    const bool apart_now =
        std::ranges::none_of(mine.replica->get_held_parts(), [&](game::PartId part) {
            return std::ranges::binary_search(theirs.replica->get_held_parts(), part);
        });
    expect(mine.takes(host) && theirs.takes(host) && apart_now &&
               !mine.replica->get_held_parts().empty() && !theirs.replica->get_held_parts().empty(),
           "far apart, each client holds its own player's part of the simulation, and stands "
           "in it as the host does");
    expect(mine.has(one) && !mine.has(two) && theirs.has(two) && !theirs.has(one) &&
               !mine.asked_of.contains(two) && !theirs.asked_of.contains(one) &&
               mine.looks_of.contains(one) && !theirs.looks_of.contains(one),
           "and is told nothing of the other's character, nor has it, nor how its player "
           "looks at the world");
    expect(!mine.has_all(host) && !theirs.has_all(host), "which the host, with both, has");

    // And comes back to within a few hundred metres.
    put(world::add_offset(host.get_simulation().get_character(one).feet, {300.0F, 0.0F, 0.0F}));
    ticks(10);
    expect(mine.in_step(host) && theirs.in_step(host) && mine.has(two) && theirs.has(one) &&
               theirs.looks_of.contains(one),
           "near each other again, each is given the other's part whole, and has it all, and "
           "how the other's player looks");

    // Then to where the portal by the first leads: the first holds that
    // too, far as it is.
    put(world::add_offset(far_east, {0.0F, 0.0F, 6.0F}));
    ticks(10);
    const world::Position before = host.get_simulation().get_character(one).feet;
    expect(mine.in_step(host) && theirs.takes(host) && mine.has(two) &&
               apart(before, host.get_simulation().get_character(two).feet) > 2000.0F,
           "what is at the far side of a portal near a player is theirs to hold too");
    const session::PredictionStats before_portal = far.ahead.get_stats();
    // The second comes by for a moment, and goes back: then the first
    // walks east, through the portal.
    put(world::add_offset(start, {4.0F, 0.0F, 3.0F}));
    put(world::add_offset(far_east, {0.0F, 0.0F, 6.0F}));
    expect(mine.in_step(host) && theirs.takes(host),
           "a character that goes from one part a client holds to another is in the one it "
           "went to");
    static_cast<void>(asked(host, game::MoveCharacter{
                                      .seat = 1,
                                      .feet = world::add_offset(start, {4.0F, 0.0F, 0.0F}),
                                  }));
    ticks(120, {.move_x = 127});
    expect(host.get_simulation().count_portals_used(one) == 1 &&
               apart(host.get_simulation().get_character(one).feet,
                     host.get_simulation().get_character(two).feet) < 100.0F,
           "the player goes through the portal, and comes out by the other");
    expect(mine.takes(host) && theirs.takes(host) && mine.has(two) && theirs.has(one),
           "and each client stands as the host does in what it holds, through it and after");
    // The third had the first by it, then the second for a while, then
    // the first gone through the portal that is by it too.
    const session::PredictionStats ahead = far.ahead.get_stats();
    expect(ahead.mismatches == 0 && before_portal.mismatches == 0 && ahead.confirmed > 200 &&
               ahead.predicted > ahead.confirmed && ahead.rollbacks > 0 &&
               far.ahead.get_simulation() != nullptr &&
               far.ahead.get_simulation()->has_character(one) &&
               far.ahead.get_simulation()->has_character(two),
           "a client some way off looks ahead through parts given and taken, and never stands "
           "otherwise than the host");
}

// A kind of object for these checks: one that waits so many ticks, asks the
// world what it carries to ask, and is gone.
class Asks final : public sim::Kind {
public:
    void step(sim::Turn& turn) const override {
        const auto number = [&](std::string_view name) {
            const sim::Value* value = turn.get_value(turn.get_self(), name);
            const double* is = value != nullptr ? std::get_if<double>(value) : nullptr;
            return is != nullptr ? *is : 0.0;
        };
        if (const double wait = number("wait"); wait > 0.0) {
            turn.set_value(turn.get_self(), "wait", wait - 1.0);
            return;
        }
        const sim::Value* ask = turn.get_value(turn.get_self(), "ask");
        if (const auto* what = ask != nullptr ? std::get_if<std::string>(ask) : nullptr) {
            turn.send_to_world(*what, {{"seed", number("seed")}, {"site", number("site")}});
        }
        turn.destroy(turn.get_self());
    }
};

// What is put on the land can be changed and taken away, and only a rule
// of the simulation asks for it: here, objects of a kind of the checks' own,
// which lie by where the player comes in.
void checks_placed(const std::shared_ptr<const land::MapLand>& map,
                   const std::filesystem::path& keep) {
    const game::WorldSetup setup = {
        .start = std::nullopt,
        .save_folder = keep,
        .block = 4,
        .levels = 11,
    };
    constexpr double kSeed = 987654.0;
    std::size_t sites_left = 0;
    {
        std::optional<game::OpenedWorld> opened = game::open_world(*map, setup);
        if (!opened) {
            expect(false, "a world is begun, to change what is placed in it");
            return;
        }
        // One that asks for the first site to be made again from another
        // seed, after a second; and one that asks for the second to be
        // taken away, a second after that.
        const world::Position by = world::add_offset(opened->level.start, {3.0F, 0.0F, 3.0F});
        sim::ObjectsState objects;
        objects.next_id = sim::IdAllocator::kFirstId + sim::IdAllocator::kBlockSize;
        objects.objects.push_back({
            .id = sim::IdAllocator::kFirstId,
            .kind = "asks",
            .owner = 0,
            .position = by,
            .values =
                {
                    {"ask", std::string("replace_site")},
                    {"seed", kSeed},
                    {"site", 1.0},
                    {"wait", 60.0},
                },
            .velocity = {},
        });
        objects.objects.push_back({
            .id = sim::IdAllocator::kFirstId + 1,
            .kind = "asks",
            .owner = 0,
            .position = by,
            .values = {{"ask", std::string("remove_site")}, {"site", 2.0}, {"wait", 120.0}},
            .velocity = {},
        });
        opened->state.objects = std::move(objects);
        const auto kinds = [] {
            sim::Kinds all = game::load_kinds();
            all.emplace("asks", std::make_unique<Asks>());
            return all;
        };
        session::Server host(game::create_host(std::move(opened->level), std::move(opened->state),
                                               map, false, {}, kinds()));
        Follower follower(host);
        follower.kinds = kinds;
        static_cast<void>(heard(host));
        // More sites may be placed as it goes, whenever looking for one is
        // done: the sites there are, are those told of and not told gone.
        std::map<std::uint32_t, places::Site> there;
        const auto told = [&](const Heard& heard_now) {
            for (const auto& [number, site] : heard_now.told_sites) {
                there[number] = site;
            }
            for (const std::uint32_t number : heard_now.gone) {
                there.erase(number);
            }
            return heard_now;
        };
        const Heard first =
            told(logs_in(host, 1, "ann")
                     ? asked(host, game::Join{.seat = 1, .character = {}, .name = "Ann"})
                     : Heard());
        expect(first.welcomes.size() == 1 && there.contains(1) && there.contains(2),
               "a player joins a world, and two sites are placed ahead");
        const auto ticks = [&](int count) {
            for (int tick = 0; tick < count; ++tick) {
                host.run_tick();
            }
            return told(heard(host));
        };
        const Heard before = ticks(30);
        expect(follower.in_step(host) && follower.has_sites(there) &&
                   std::ranges::count(before.sites, 1U) == 0 && before.gone.empty(),
               "of which one that follows has those over the parts it holds, and nothing more "
               "is told of them");
        const Heard changed = ticks(60);
        expect(std::ranges::count(changed.sites, 1U) == 1 && changed.gone.empty() &&
                   follower.in_step(host) && follower.has_sites(there),
               "a rule asks for a site to be changed: a client that is shown it is told of it "
               "again, as it now is");
        const Heard taken = ticks(60);
        expect(taken.gone == std::vector<std::uint32_t>{2} && !there.contains(2) &&
                   follower.in_step(host) && follower.has_sites(there),
               "and for one to be taken away: a client that is shown it is told it is gone, "
               "and one that follows has it no longer");
        sites_left = there.size();
    }
    // Opened again: what the host kept.
    std::optional<game::OpenedWorld> again = game::open_world(*map, setup);
    if (!again) {
        expect(false, "the world is opened again after what was placed was changed");
        return;
    }
    // The sites that are over the land for some kilometres round where the
    // player came in: found by the columns they are over.
    places::PlacedSites& places = *again->state.places;
    const world::Cell from = world::get_cell(again->level.start);
    const world::Cell round(4000 * world::kCellsPerMetre, 0, 4000 * world::kCellsPerMetre);
    const bool none_read = places.get_sites().empty();
    const bool came = places.load_area(from - round, from + round);
    const places::PlacedSite* one = places.find(1);
    expect(none_read && came && one != nullptr &&
               one->placement.seed == static_cast<std::uint64_t>(kSeed) &&
               places.find(2) == nullptr && places.find_or_load(2) == nullptr &&
               places.get_sites().size() == sites_left &&
               !places.load_area(from - round, from + round),
           "the site that was changed is found where it is, kept as it was changed, and the one "
           "taken away is not kept");
    // Nothing says the one that was taken away is over anything.
    std::size_t over_taken = 0;
    std::size_t over_any = 0;
    again->state.store->scan("column_site/", [&](std::string_view key, std::string_view) {
        over_any += 1;
        over_taken += key.ends_with("/0000000002") ? 1 : 0;
        return true;
    });
    expect(over_any >= sites_left && over_taken == 0,
           "each site that is kept is kept as over the columns it is over, and one taken away "
           "as over none");
    expect(places.get_next_number() >= 3,
           "and no site to come is given the number of the one that went");
    // The keys and doors there are, are those of the site there is, as it
    // now is.
    const std::vector<std::string> objects = kept_objects(*again->state.store);
    const auto count_of = [&](std::string_view kind) {
        return static_cast<std::size_t>(
            std::ranges::count_if(objects, [&](const std::string& object) {
                return object.find(std::format(" {} ", kind)) != std::string::npos;
            }));
    };
    std::size_t locks = 0;
    for (const auto& [number, site] : places.get_sites()) {
        locks += static_cast<std::size_t>(
            std::ranges::count(site.dungeon.objects, "door", &world::LevelObject::kind));
    }
    expect(one != nullptr && locks > 0 && count_of("door") == locks && count_of("key") == locks &&
               count_of("site") == places.get_sites().size() && count_of("asks") == 0,
           "the keys and doors of what was there went with it, and those of what is there now "
           "are there, with the object that stands for each site");
}

// A world for a planner of the checks' own, with one player in it who
// stands still.
class Stood final : public game::Planner::WorldAccess {
public:
    Stood(const world::Land& land, const world::Position& at) : land_(land), at_(at) {
        player_.number = 1;
    }

    [[nodiscard]] const world::Land& get_land() const override {
        return land_;
    }
    [[nodiscard]] places::PlacedSites& get_placed_sites() override {
        return placed_sites_;
    }
    [[nodiscard]] std::vector<std::uint64_t> get_players() const override {
        return {1};
    }
    [[nodiscard]] std::optional<game::Planner::Player>
    find_player(std::uint64_t number) const override {
        return number == 1 ? std::optional(game::Planner::Player{.saved = &player_, .at = at_})
                           : std::nullopt;
    }
    [[nodiscard]] places::Viewpoints find_remembered(world::Cell /*near*/,
                                                     std::int32_t /*reach*/) const override {
        return {};
    }
    void handle_placed(std::uint32_t /*number*/) override {}

private:
    const world::Land& land_;
    places::PlacedSites placed_sites_;
    places::Player player_;
    world::Position at_;
};

// What a planner's script asks for is done, or is refused where it has to
// be; and one that fails, or whose player leaves, does no harm.
void checks_planner(const std::shared_ptr<const land::MapLand>& map,
                    const std::filesystem::path& folder) {
    const std::optional<game::OpenedWorld> opened = game::open_world(
        *map, {.start = std::nullopt, .save_folder = std::nullopt, .block = 4, .levels = 11});
    if (!opened || !opened->level.land) {
        expect(false, "there is land for a planner to put things on");
        return;
    }
    const world::Land& land = *opened->level.land;
    const auto script = [&](std::string_view step) {
        std::filesystem::path file = folder / "planner.luau";
        std::ofstream(file) << "return { step = function(player, world)\n" << step << "\nend }\n";
        return file;
    };
    // Every spot found is tried twice: each but the first of those over one
    // another is taken by then, and so is each a second time.
    Stood greedy(land, opened->level.start);
    game::Planner all(greedy, script(R"(
        local before = #world:find_near(player.at, 800)
        for _, spot in world:find({ "dungeon" }, player.at, 400, 550) do
            assert(not (world:place(spot) and world:place(spot)))
        end
        assert(#world:find_near(player.at, 800) >= before)
    )"));
    const int placed = all.run_turns_for(1);
    bool apart = true;
    for (const auto& [number, one] : greedy.get_placed_sites().get_sites()) {
        const world::Cell high = one.area.low + one.area.size;
        apart = apart && greedy.get_placed_sites().find_in_area(one.area.low, high).size() == 1;
    }
    expect(placed > 2 &&
               greedy.get_placed_sites().get_sites().size() == static_cast<std::size_t>(placed) &&
               apart,
           "a planner puts nothing where something has been put since it looked");

    // One that fails is tried again later, and places nothing; and so is
    // one that is no script at all.
    Stood failing(land, opened->level.start);
    game::Planner fails(failing, script("world:find({ 'castle' }, player.at, 400, 550)"));
    game::Planner none(failing, folder / "not_there.luau");
    for (int tick = 0; tick < 700; ++tick) {
        fails.run_tick();
        none.run_tick();
    }
    expect(fails.run_turns_for(1) == 0 && none.run_turns_for(1) == 0 &&
               failing.get_placed_sites().get_sites().empty(),
           "a planner whose script fails, or is not there, places nothing");

    // A player who leaves while spots are being looked for for them.
    Stood leaving(land, opened->level.start);
    game::Planner left(leaving, script(R"(
        world:place(world:find({ "dungeon" }, player.at, 400, 550)[1])
    )"));
    left.run_tick();
    left.remove_player(1);
    expect(leaving.get_placed_sites().get_sites().empty(),
           "a turn comes to nothing when its player leaves");
}

// What a player has done is by what the rules of the simulation say, and by
// nothing the host sees for itself: the object that stands for a site says
// who goes into its dungeon, and who has come out of its way out. It
// counts whichever site it is; and going into one has another placed near.
void checks_done(const std::shared_ptr<const land::MapLand>& map,
                 const std::filesystem::path& keep) {
    const game::WorldSetup setup = {
        .start = std::nullopt,
        .save_folder = keep,
        .block = 4,
        .levels = 11,
    };
    std::optional<game::OpenedWorld> opened = game::open_world(*map, setup);
    if (!opened) {
        expect(false, "a world is begun, for a player to do what is in it");
        return;
    }
    session::Server host(
        game::create_host(std::move(opened->level), std::move(opened->state), map, false));
    Follower follower(host);
    std::map<std::uint32_t, places::Site> sites;
    const auto told = [&](const Heard& now) {
        for (const auto& [number, site] : now.told_sites) {
            sites[number] = site;
        }
    };
    const auto ticks = [&](int count) {
        for (int tick = 0; tick < count; ++tick) {
            host.run_tick();
        }
        told(heard(host));
    };
    const auto put = [&](const world::Position& feet) {
        told(asked(host, game::MoveCharacter{.seat = 1, .feet = feet}));
        ticks(3);
    };
    const auto done = [&] {
        const std::vector<game::CharacterInfo> all = listed(host, 1);
        return all.size() == 1 ? all.front().sites_finished : std::size_t{99};
    };
    if (logs_in(host, 1, "ann")) {
        told(asked(host, game::Join{.seat = 1, .character = {}, .name = "Ann"}));
    }
    ticks(10);
    if (!sites.contains(1) || !sites.contains(2)) {
        expect(false, "a player joins a world with two sites near to do");
        return;
    }
    const places::Site first = sites.at(1);
    const places::Site second = sites.at(2);
    const auto way_out = [](const places::Site& site) {
        return world::add_offset(world::make_position(site.cutting.exit), {0.5F, 0.5F, 0.0F});
    };
    // By the way out of each, without having been in either.
    put(way_out(first));
    put(way_out(second));
    ticks(90);
    expect(sites.size() == 2 && done() == 0,
           "one who comes to a way out from outside has not been through, and with two sites "
           "near to do no more are placed");
    // Just inside the way into the second: another is looked for aside,
    // which takes as long as it takes.
    put(world::add_offset(dungeon::get_entrance(second.envelope), {2.0F, 0.5F, 0.0F}));
    const auto began = std::chrono::steady_clock::now();
    while (sites.size() < 3 && std::chrono::steady_clock::now() - began < std::chrono::seconds(5)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        ticks(1);
    }
    expect(sites.size() == 3 && done() == 0 && follower.in_step(host),
           "going into the dungeon of either has another placed");
    // And from inside it to its way out, as its portal puts them.
    put(way_out(second));
    expect(done() == 1 && follower.in_step(host),
           "and coming out of its way out is having done it, whichever was placed first");
}

// A client is shown a site whole while a character of its players is near
// enough to go into it, only what is seen of it from outside as far as a
// site is seen, and nothing of it further off; and its own simulation has
// the sites over the parts it holds, and no others.
void checks_range(const std::shared_ptr<const land::MapLand>& map) {
    const game::WorldSetup setup = {
        .start = std::nullopt,
        .save_folder = std::nullopt,
        .block = 4,
        .levels = 11,
    };
    std::optional<game::OpenedWorld> opened = game::open_world(*map, setup);
    if (!opened) {
        expect(false, "a world is begun, for a player to go near sites and far from them in");
        return;
    }
    const world::Position start = opened->level.start;
    session::Server host(
        game::create_host(std::move(opened->level), std::move(opened->state), map, false));
    Follower follower(host);
    // The sites the client is shown, and whether each is shown whole; and
    // how many times it has been told of the first.
    std::map<std::uint32_t, places::Site> shown;
    std::map<std::uint32_t, bool> whole;
    int first_told = 0;
    const auto told = [&](const Heard& now) {
        for (const auto& [number, site] : now.told_sites) {
            shown[number] = site;
            whole[number] = now.whole.at(number);
        }
        for (const std::uint32_t number : now.gone) {
            shown.erase(number);
            whole.erase(number);
        }
        first_told += static_cast<int>(std::ranges::count(now.sites, 1U));
        return now;
    };
    const Heard joined = told(asked(host, game::Join{.seat = 1, .character = {}, .name = "Ann"}));
    if (joined.welcomes.size() != 1 || !shown.contains(1) || !shown.contains(2)) {
        expect(false, "a player joins a world, and is shown the two sites ahead");
        return;
    }
    const sim::CharacterId who = joined.welcomes.front().character;
    const places::Site first = shown.at(1);
    // How far the character is from a site, seen from above, in metres.
    const auto off = [&](const places::Site& site) {
        const world::Box extent = places::get_site_area(site);
        const world::Cell at = world::get_cell(host.get_simulation().get_character(who).feet);
        const int east = std::max({extent.low.x - at.x, at.x - (extent.low.x + extent.size.x), 0});
        const int south = std::max({extent.low.z - at.z, at.z - (extent.low.z + extent.size.z), 0});
        return std::hypot(east, south) / world::kCellsPerMetre;
    };
    const auto put = [&](const world::Position& feet) {
        told(asked(host, game::MoveCharacter{.seat = 1, .feet = feet}));
        for (int tick = 0; tick < 3; ++tick) {
            host.run_tick();
        }
        told(heard(host));
    };
    const auto as_near = [&] {
        return std::ranges::all_of(shown, [&](const auto& each) {
            return whole.at(each.first) == (off(each.second) <= 256.0);
        });
    };
    put(start);
    expect(as_near() && follower.in_step(host) && follower.has_sites(shown),
           "a client is shown the sites its player is near, whole only if near enough to go "
           "in, and its own simulation has those over the parts it holds");
    // Three kilometres off.
    put(world::add_offset(start, {-3000.0F, 0.0F, 0.0F}));
    expect(shown.empty() && follower.in_step(host) && follower.holes() == 0,
           "far from every site, it is shown none and has none");
    // A kilometre west of the first; then just inside its way in.
    const world::Position out = world::make_position(first.cutting.exit);
    put(world::add_offset(out, {-1000.0F, 0.5F, 0.0F}));
    expect(shown.contains(1) && !whole.at(1) && as_near() && follower.has_sites(shown),
           "a site come back to from far off is shown again, as it is seen from outside");
    put(world::add_offset(dungeon::get_entrance(first.envelope), {2.0F, 0.5F, 0.0F}));
    expect(shown.contains(1) && whole.at(1) && follower.in_step(host) &&
               follower.has_sites(shown) && follower.holes() >= 1,
           "and whole once the player is at it, when its own simulation has it too");
    // A little way off it is kept whole, and is not told again; further,
    // it is told as it is seen from outside.
    const int before = first_told;
    put(world::add_offset(out, {-300.0F, 0.5F, 0.0F}));
    const double little = off(first);
    const bool kept = shown.contains(1) && whole.at(1) && first_told == before;
    put(world::add_offset(out, {-600.0F, 0.5F, 0.0F}));
    expect(little > 256.0 && little < 384.0 && kept && shown.contains(1) && !whole.at(1) &&
               first_told == before + 1 && follower.in_step(host) && follower.has_sites(shown),
           "a site shown whole stays whole a little further off than it came to be, and then "
           "is shown from outside again");
}

int run(const char* map_path) {
    const physics::Runtime runtime;
    checks_level();
    checks_looks();
    checks_recipes();
    checks_telling_again();
    checks_key_kept();
    checks_level_shared();
    checks_used_once();
    checks_flying();
    checks_ahead_alone();
    checks_ahead_together();
    checks_bytes();
    checks_transport();
    std::optional<land::Map> read = land::load_map(map_path);
    if (!read || !land::can_make_land(*read)) {
        std::printf("FAILED: %s is not a map that makes land\n", map_path);
        return 1;
    }
    // Level, as the world scene has it until land is made for the game.
    const auto map = std::make_shared<const land::MapLand>(land::flatten(std::move(*read), 100));
    check::Folder keep("hostcheck");
    checks_parts(map);
    checks_world(map, keep.path(), map_path);
    keep.empty();
    checks_begun(map, keep.path());
    keep.empty();
    checks_placed(map, keep.path());
    keep.empty();
    checks_planner(map, keep.path());
    keep.empty();
    checks_done(map, keep.path());
    keep.empty();
    checks_range(map);
    checks_accounts(map, keep.path());
    return check::summary("ersatsz-hostcheck");
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: ersatsz-hostcheck MAP\n");
        return 2;
    }
    return check::guarded([&] { return run(argv[1]); });
}
