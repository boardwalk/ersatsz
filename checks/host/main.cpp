// Checks the host with several players: joining, seats, input, accounts,
// prediction, the transport, and a world that is saved and opened again. The
// world is made from the map MAP, made level: a small map from ersatsz-mapgen
// is enough. Usage: ersatsz-hostcheck MAP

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
#include "timing/timing.h"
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
#include <print>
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

// The host's messages since the last look, sorted by type.
struct Heard {
    std::vector<game::Welcome> welcomes;
    std::vector<game::JoinRefused> refused;
    std::vector<game::CharacterList> lists;
    std::size_t placed = 0;
    // The numbers of the sites shown.
    std::vector<std::uint32_t> sites;
    std::vector<std::uint32_t> gone;
    std::map<std::uint32_t, places::Site> told_sites;
    // True for a site that was last shown whole.
    std::map<std::uint32_t, bool> whole;
    std::size_t worlds = 0;
    int logged_in = 0;
    std::vector<session::SeatCleared> left;
};

// The messages on the host's own link. `following` has those that a simulation
// follows, and `said` has all of them.
struct Sorted {
    std::deque<session::HostMessage> following;
    std::deque<session::HostMessage> said;
};

// Holds on to every link, so that a later link cannot get the address of an
// earlier one.
Sorted& sort_messages(const std::shared_ptr<session::Link>& link) {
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

Heard receive_all(session::Server& host) {
    host.receive_messages();
    Heard all;
    std::deque<session::HostMessage>& told = sort_messages(host.get_link()).said;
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

Heard send_request(session::Server& host, const session::ClientMessage& what) {
    host.get_link()->to_host.push_back(what);
    return receive_all(host);
}

// A client with its own simulation, kept in step only by the messages on its
// link.
struct Follower {
    // Shares the link of the host's own client, and holds all that its
    // players reach. With `apart` it has no players, and holds nothing.
    explicit Follower(session::Server& host, bool apart = false)
        : Follower(apart ? host.connect() : host.get_link(), apart) {}
    Follower(std::shared_ptr<session::Link> own, bool apart) : link(std::move(own)), apart(apart) {
        link->to_host.emplace_back(session::Follow{});
    }

    // True if every tick so far matched the host's, and no part with a
    // character in it is missing.
    [[nodiscard]] bool is_in_step(const session::Server& host) {
        return apply_messages(host) && (apart || has_all(host));
    }

    // Only looks at parts with a character in them. The host may briefly have
    // others, which belong to no client.
    [[nodiscard]] bool has_all(const session::Server& host) const {
        return std::ranges::all_of(
            host.get_simulation().get_occupied_columns(), [&](game::PartId part) {
                return std::ranges::binary_search(replica->get_held_parts(), part) ||
                       host.get_simulation().save_column(part).characters.empty();
            });
    }

    // Returns false if a tick did not match the host's.
    [[nodiscard]] bool apply_messages(const session::Server& host) {
        std::deque<session::HostMessage>& told =
            apart ? link->to_client : sort_messages(link).following;
        for (; !told.empty(); told.pop_front()) {
            const session::HostMessage& each = told.front();
            if (std::unique_ptr<game::FollowerWorld> world =
                    kinds ? game::create_follower_world(each, kinds())
                          : game::create_follower_world(each)) {
                if (replica == nullptr) {
                    replica = std::make_unique<session::Replica>(std::move(world));
                }
            } else if (std::holds_alternative<game::SiteShown>(each) ||
                       std::holds_alternative<game::AccountsInfo>(each)) {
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
        // Each tick was compared by its hash. The host's current state may
        // already differ, for instance by a site it has just placed.
        return good && replica && replica->is_started() &&
               replica->get_simulation().get_tick() == host.get_simulation().get_tick();
    }

    [[nodiscard]] bool has_character(sim::CharacterId character) const {
        return replica != nullptr && replica->get_simulation().has_character(character);
    }

    // The land has one hole for each site.
    [[nodiscard]] std::size_t count_holes() const {
        if (replica == nullptr || !replica->get_world().get_level().land) {
            return 0;
        }
        return replica->get_world().get_level().land->holes.size();
    }

    // True if it has exactly those of `sites` that are over the parts it holds.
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
    // Set when the host has other kinds of object than the game's own.
    std::function<sim::Kinds()> kinds;
    // The characters it was told the input of, and those it was told the look
    // of.
    std::set<sim::CharacterId> asked_of;
    std::set<sim::CharacterId> looks_of;
};

// A client with a slow link, whose simulation predicts ahead of the host's.
struct Far {
    // With `reading`, all messages are sent as bytes.
    Far(session::Server& host, const session::LagOptions& setup,
        std::unique_ptr<session::MessageReader> reading = nullptr)
        : lag(host.connect(), setup, std::move(reading)), ahead(lag.get_link()) {}

    // A tick of the client and the link. The host's tick comes after it.
    void run_tick(const std::map<session::Seat, sim::Input>& asked = {}) {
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
    void run_both(session::Server& host, const std::map<session::Seat, sim::Input>& asked = {}) {
        run_tick(asked);
        host.run_tick();
        hosted[host.get_simulation().get_tick()] = host.get_simulation().hash();
    }

    // The number of ticks compared, and if all were predicted exactly.
    struct Alike {
        int ticks = 0;
        bool all = true;
    };
    [[nodiscard]] Alike compare_ticks(std::uint64_t from) const {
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
    // The hash of each tick, as last predicted by the client and as run by the
    // host.
    std::map<std::uint64_t, std::uint64_t> looked;
    std::map<std::uint64_t, std::uint64_t> hosted;
    // The most ticks the client has been ahead of what the host confirmed.
    std::uint64_t furthest = 0;
};

// Turns every `side` ticks, and jumps in the middle of each side.
sim::Input walk_square(int tick, int side) {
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

// For a seat of the host's own client.
std::vector<game::CharacterInfo> request_characters(session::Server& host, session::Seat seat) {
    const Heard all = send_request(host, game::ListCharacters{.seat = seat});
    return all.lists.size() == 1 ? all.lists.front().characters
                                 : std::vector<game::CharacterInfo>();
}

// The host only compares proofs, so any will do here.
bool log_in(session::Server& host, session::Seat seat, const char* name) {
    return send_request(host, game::Login{.seat = seat, .name = name, .proof = {1, 2, 3}})
               .logged_in == 1;
}

float measure_distance(const world::Position& a, const world::Position& b) {
    const world::Vec3 between = world::get_offset(a, b);
    return std::hypot(between.x, between.y, between.z);
}

// A floor of 20 by 10 metres, with the start near its west end.
world::Level make_floor_level() {
    world::Level level;
    const world::Cell base(5000, 20, -3000);
    level.pieces.push_back(world::make_grid_piece(
        world::Shape::Box, {.low = base + world::Cell(0, -2, 0), .size = {40, 2, 20}},
        world::Surface::Stone, world::Side::East));
    level.start = world::make_position(base + world::Cell(4, 0, 10));
    return level;
}

// Puts a key 1.5 m west of the start, and its door far to the east.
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

std::size_t count_keys(const sim::Simulation& simulation,
                       const std::vector<sim::ObjectInfo>& objects, std::uint64_t lock) {
    return static_cast<std::size_t>(
        std::ranges::count_if(objects, [&](const sim::ObjectInfo& object) {
            const sim::Value* carried = simulation.get_value(object.id, "lock");
            const double* number = carried != nullptr ? std::get_if<double>(carried) : nullptr;
            return object.kind == "key" && number != nullptr &&
                   static_cast<std::uint64_t>(*number) == lock;
        }));
}

// Also false if there is not exactly one such key.
bool is_key_on_ground(const sim::Simulation& simulation, std::uint64_t lock) {
    std::vector<sim::ObjectInfo> lying = simulation.get_objects();
    std::erase_if(lying, [](const sim::ObjectInfo& object) { return object.owner != 0; });
    return count_keys(simulation, simulation.get_objects(), lock) == 1 &&
           count_keys(simulation, lying, lock) == 1;
}

bool is_key_held_by(const sim::Simulation& simulation, sim::CharacterId who, std::uint64_t lock) {
    return count_keys(simulation, simulation.get_objects(), lock) == 1 &&
           count_keys(simulation, simulation.get_held_objects(who), lock) == 1;
}

sim::Input walk_west_and_use(const sim::Simulation& simulation, sim::CharacterId who) {
    return {.move_x = -127, .use = simulation.find_usable_object(who).value_or(0)};
}

// A client that only follows. Messages take `kAway` ticks each way.
struct Followed {
    static constexpr std::uint64_t kAway = 5;

    Followed(session::Server& host, std::shared_ptr<session::Link> to)
        : link(std::move(to)), told(host.get_simulation().get_tick()), seen(told) {}

    // The first message with the tick `lost` does not arrive. With `dark`,
    // nothing arrives.
    void run_both(session::Server& host, std::uint64_t lost, bool dark) {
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

    [[nodiscard]] bool has_caught_up(const session::Server& host) const {
        return told + kAway == host.get_simulation().get_tick();
    }

    std::shared_ptr<session::Link> link;
    // The ticks on their way to the client, and its reports on their way to the
    // host, by when they arrive.
    std::map<std::uint64_t, std::vector<std::uint64_t>> coming;
    std::map<std::uint64_t, session::FollowProgress> saying;
    std::set<std::uint64_t> has;
    // Has every tick up to `told`. `seen` is the newest it has.
    std::uint64_t told;
    std::uint64_t seen;
    // The number of times each tick was sent.
    std::map<std::uint64_t, int> times;
    std::uint64_t tellings = 0;
};

// A lost tick is sent again after a round trip, together with a few that have
// been waited for as long.
void check_resent_ticks() {
    session::Server host(game::create_host(make_floor_level(), std::nullopt, nullptr, false));
    static_cast<void>(receive_all(host));
    const std::shared_ptr<session::Link> link = host.connect();
    link->to_host.emplace_back(session::Follow{.resend = true});
    host.receive_messages();
    Followed client(host, link);
    for (int tick = 0; tick < 200; ++tick) {
        client.run_both(host, 0, false);
    }
    expect(client.tellings == 200 && client.has_caught_up(host),
           "a distant client gets each tick once when nothing is lost");
    const std::uint64_t lost = host.get_simulation().get_tick() + 20;
    for (int tick = 0; tick < 100; ++tick) {
        client.run_both(host, lost, false);
    }
    expect(client.times[lost] == 2 && client.has_caught_up(host) &&
               client.tellings - 300 <= 2 * ((2 * Followed::kAway) + 3),
           "lost ticks are sent again, with no more than a round trip's worth of others");
    const std::uint64_t before = client.tellings;
    for (int tick = 0; tick < 120; ++tick) {
        client.run_both(host, 0, true);
    }
    const std::uint64_t dark = client.tellings - before;
    for (int tick = 0; tick < 60; ++tick) {
        client.run_both(host, 0, false);
    }
    expect(dark < 300 && client.has_caught_up(host),
           "a silent client is sent little until it answers, and then everything it missed");
}

// Leaves at every moment before, during and after taking the key.
void check_key_kept_on_leaving() {
    constexpr std::uint64_t kLock = 7;
    int lost = 0;
    int taken = 0;
    for (int leaves = 0; leaves < 30; ++leaves) {
        world::Level level = make_floor_level();
        put_lock(level, kLock);
        session::Server host(game::create_host(std::move(level), std::nullopt, nullptr, false));
        static_cast<void>(receive_all(host));
        static_cast<void>(
            send_request(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}}));
        for (int tick = 0; tick < leaves; ++tick) {
            const sim::CharacterId who = host.get_simulation().get_characters().front();
            host.get_link()->to_host.emplace_back(
                session::Input{.seat = 1, .input = walk_west_and_use(host.get_simulation(), who)});
            host.run_tick();
            taken += is_key_held_by(host.get_simulation(), who, kLock) ? 1 : 0;
        }
        static_cast<void>(send_request(host, game::Leave{.seat = 1}));
        host.run_tick();
        host.run_tick();
        // With no player near, the level's objects are not in the simulation.
        lost += host.get_simulation().get_objects().empty() ? 0 : 1;
        static_cast<void>(
            send_request(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}}));
        host.run_tick();
        lost += is_key_on_ground(host.get_simulation(), kLock) ? 0 : 1;
    }
    expect(lost == 0 && taken > 0, "a key is on the ground again after the character that was "
                                   "taking it leaves, also when it rests with nobody there");
}

void check_shared_level() {
    world::Level level = make_floor_level();
    constexpr std::uint64_t kLock = 7;
    put_lock(level, kLock);
    session::Server host(game::create_host(std::move(level), std::nullopt, nullptr, false));
    Follower follower(host);
    static_cast<void>(receive_all(host));
    static_cast<void>(
        send_request(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}}));
    const Heard second =
        send_request(host, game::Join{.seat = 2, .character = std::nullopt, .name = {}});
    static_cast<void>(send_request(host, game::Leave{.seat = 1}));
    const Heard back =
        send_request(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    if (second.welcomes.empty() || back.welcomes.empty()) {
        expect(false, "two players join a level with a lock");
        return;
    }
    const sim::CharacterId stander = second.welcomes.front().character;
    const sim::CharacterId taker = back.welcomes.front().character;
    const sim::Simulation& simulation = host.get_simulation();
    expect(measure_distance(simulation.get_character(taker).feet,
                            simulation.get_character(stander).feet) > 1.0F,
           "a player who joins after another left does not start inside the others");
    for (int tick = 0; tick < 40 && !is_key_held_by(simulation, taker, kLock); ++tick) {
        host.get_link()->to_host.emplace_back(
            session::Input{.seat = 1, .input = walk_west_and_use(simulation, taker)});
        host.run_tick();
    }
    static_cast<void>(send_request(
        host, game::MoveCharacter{.seat = 2, .feet = simulation.get_character(stander).feet}));
    host.run_tick();
    host.run_tick();
    expect(is_key_held_by(simulation, taker, kLock) && !is_key_on_ground(simulation, kLock),
           "removing one player does not affect a key that another holds");
    static_cast<void>(send_request(host, game::Leave{.seat = 1}));
    expect(is_key_on_ground(simulation, kLock),
           "a key is back on the ground after its holder leaves");
    for (int tick = 0; tick < 10; ++tick) {
        host.run_tick();
    }
    expect(follower.is_in_step(host) && follower.ticks > 5,
           "the follower matches the host after keys are taken and put back");
}

// Counts its uses.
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

// `at_once` is about the client's simulation, and `then` about the host's.
// `times` is out of `kTimes` requests.
struct Rung {
    static constexpr int kTimes = 40;
    bool at_once = false;
    bool then = false;
    double times = 0.0;
    bool put_down = false;
};

Rung use_from_afar(const session::LagOptions& setup) {
    world::Level level = make_floor_level();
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
    static_cast<void>(receive_all(host));
    Far far(host, setup);
    far.lag.get_link()->to_host.emplace_back(
        game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    const auto turns = [&](int count) {
        for (int tick = 0; tick < count; ++tick) {
            far.run_both(host);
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
    // The key goes first, because the client's rules do not know the bell.
    Rung rung;
    far.run_both(host, {{1, sim::Input{.use = found("key")}}});
    rung.at_once = is_key_held_by(*far.ahead.get_simulation(), who, kLock) &&
                   is_key_on_ground(host.get_simulation(), kLock);
    turns(30);
    rung.then = is_key_held_by(host.get_simulation(), who, kLock);
    for (int tick = 0; tick < Rung::kTimes * 7; ++tick) {
        far.run_both(host, {{1, sim::Input{.use = tick % 7 == 0 ? bell : 0}}});
    }
    turns(60);
    const sim::Value* value = host.get_simulation().get_value(bell, "rung");
    const double* times = value != nullptr ? std::get_if<double>(value) : nullptr;
    rung.times = times != nullptr ? *times : 0.0;
    far.run_both(host, {{1, sim::Input{.drop = found("key")}}});
    turns(30);
    rung.put_down = is_key_on_ground(host.get_simulation(), kLock);
    return rung;
}

void check_used_once() {
    const Rung far = use_from_afar({.delay = 4, .jitter = 0, .loss = 0.0F, .seed = 5});
    expect(far.at_once && far.then,
           "a player's use of an object happens at once on the client, and then on the host");
    expect(far.times == Rung::kTimes, "each request to use an object happens once");
    expect(far.put_down, "an object put down is in the same place on the client and the host");
    const Rung lossy = use_from_afar({.delay = 4, .jitter = 2, .loss = 0.1F, .seed = 5});
    expect(lossy.times <= Rung::kTimes && lossy.times >= Rung::kTimes * 0.9,
           "no request happens twice on a connection that loses and reorders packets");
}

void check_prediction_alone() {
    session::Server host(game::create_host(make_floor_level(), std::nullopt, nullptr, false));
    static_cast<void>(receive_all(host));
    Far far(host, {.delay = 3, .jitter = 0, .loss = 0.0F, .seed = 1});
    for (int tick = 0; tick < 20; ++tick) {
        far.run_both(host);
    }
    far.lag.get_link()->to_host.emplace_back(
        game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    for (int tick = 0; tick < 100; ++tick) {
        far.run_both(host);
    }
    expect(far.welcomes.size() == 1 && far.ahead.get_simulation() != nullptr,
           "a distant client follows the host and has a player join");
    if (far.welcomes.empty() || far.ahead.get_simulation() == nullptr) {
        return;
    }
    const sim::CharacterId who = far.welcomes.front().character;
    const std::uint64_t ahead_by =
        far.ahead.get_stats().predicted - host.get_simulation().get_tick();
    expect(ahead_by >= 5 && ahead_by <= 8,
           "the client stays slightly further ahead than a request takes to reach the host");
    // The client's own simulation reacts at once, and the host's not yet.
    const world::Position before = far.ahead.get_simulation()->get_character(who).feet;
    const world::Position hosts = host.get_simulation().get_character(who).feet;
    far.run_both(host, {{1, {.move_x = 127}}});
    far.run_both(host, {{1, {.move_x = 127}}});
    expect(world::get_offset(before, far.ahead.get_simulation()->get_character(who).feet).x >
                   0.02F &&
               measure_distance(hosts, host.get_simulation().get_character(who).feet) < 0.001F,
           "a player's input takes effect on the client before the host receives it");
    const session::PredictionStats settled = far.ahead.get_stats();
    const std::uint64_t from = host.get_simulation().get_tick() + 1;
    for (int tick = 0; tick < 240; ++tick) {
        far.run_both(host, {{1, walk_square(tick, 40)}});
    }
    const session::PredictionStats after = far.ahead.get_stats();
    const Far::Alike alike = far.compare_ticks(from);
    expect(after.rollbacks == settled.rollbacks && after.mismatches == 0 && alike.all &&
               alike.ticks >= 230,
           "with nobody else there every predicted tick is right");
    expect(measure_distance(hosts, host.get_simulation().get_character(who).feet) > 0.5F ||
               host.get_simulation().get_character(who).velocity.x != 0.0F,
           "the host moves the character as requested");
}

void check_prediction_together() {
    session::Server host(game::create_host(make_floor_level(), std::nullopt, nullptr, false));
    static_cast<void>(receive_all(host));
    static_cast<void>(
        send_request(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}}));
    Far far(host, {.delay = 2, .jitter = 2, .loss = 0.2F, .seed = 7});
    far.lag.get_link()->to_host.emplace_back(
        game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    for (int tick = 0; tick < 100; ++tick) {
        far.run_both(host);
    }
    expect(far.welcomes.size() == 1, "a client with a bad connection has a player join");
    if (far.welcomes.empty()) {
        return;
    }
    const sim::CharacterId who = far.welcomes.front().character;
    const world::Position from = host.get_simulation().get_character(who).feet;
    float gone = 0.0F;
    for (int tick = 0; tick < 600; ++tick) {
        host.get_link()->to_host.emplace_back(
            session::Input{.seat = 1, .input = walk_square(tick, 25)});
        far.run_both(host, {{1, walk_square(tick + 60, 30)}});
        gone =
            std::max(gone, measure_distance(from, host.get_simulation().get_character(who).feet));
    }
    const session::PredictionStats busy = far.ahead.get_stats();
    // A tick may be lost three or four times in a row, a round trip each. That
    // is about a second, and the client waits at two.
    expect(busy.mismatches == 0 && busy.rollbacks > 10 && busy.repeated_ticks > busy.rollbacks &&
               gone > 1.5F && far.furthest < 90,
           "the client rolls back when it guessed another player wrongly, and matches the host");
    for (int tick = 0; tick < 100; ++tick) {
        host.get_link()->to_host.emplace_back(session::Input{.seat = 1, .input = {}});
        far.run_both(host, {{1, {}}});
    }
    // Everyone has stood still for a while, so predictions should be right
    // again.
    const std::uint64_t quiet = host.get_simulation().get_tick() + 1;
    for (int tick = 0; tick < 60; ++tick) {
        host.get_link()->to_host.emplace_back(session::Input{.seat = 1, .input = {}});
        far.run_both(host, {{1, {}}});
    }
    const Far::Alike alike = far.compare_ticks(quiet);
    expect(far.ahead.get_stats().mismatches == 0 && alike.all && alike.ticks >= 40,
           "when nothing moves, the client predicts exactly what the host does");
    // After eleven seconds of silence the host stops sending. The client then
    // asks to follow again.
    for (int tick = 0; tick < 660; ++tick) {
        far.lag.advance();
        host.run_tick();
    }
    for (int tick = 0; tick < 200; ++tick) {
        host.get_link()->to_host.emplace_back(
            session::Input{.seat = 1, .input = walk_square(tick, 25)});
        far.run_both(host, {{1, {}}});
    }
    const session::PredictionStats again = far.ahead.get_stats();
    expect(again.mismatches == 0 && host.get_simulation().get_tick() - again.confirmed < 20 &&
               far.ahead.get_confirmed_simulation()->hash() != 0,
           "a client that the host stopped sending to can follow again");
}

// The client makes the dungeon for itself, from the host's recipe.
void check_messages_as_bytes() {
    const game::Recipe recipe = game::make_first_dungeon_recipe();
    std::optional<game::Level> made = game::make_level(recipe, {});
    expect(made.has_value(), "the first dungeon is generated");
    if (!made) {
        return;
    }
    session::Server host(
        game::create_host(std::move(made->level), std::nullopt, nullptr, false, recipe));
    static_cast<void>(receive_all(host));
    Far far(host, {.delay = 2, .jitter = 1, .loss = 0.1F, .seed = 5},
            std::make_unique<session::MessageReader>(""));
    std::deque<session::ClientMessage>& asks = far.lag.get_link()->to_host;
    asks.emplace_back(game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    for (int tick = 0; tick < 60; ++tick) {
        far.run_both(host);
    }
    // The seat is taken, and this host keeps no accounts.
    asks.emplace_back(game::Join{.seat = 1, .character = 7, .name = {}});
    asks.emplace_back(game::ListCharacters{.seat = 1});
    asks.emplace_back(game::Login{.seat = 2, .name = "ann", .proof = {4, 5, 6}});
    // Joins while the character is running, so the simulation's state is sent
    // as bytes.
    std::unique_ptr<Far> late;
    for (int tick = 0; tick < 200; ++tick) {
        if (tick == 110) {
            late = std::make_unique<Far>(host,
                                         session::LagOptions{.delay = 1, .jitter = 0, .loss = 0.0F},
                                         std::make_unique<session::MessageReader>(""));
        }
        far.run_tick({{1, walk_square(tick, 25)}});
        if (late) {
            late->run_tick();
        }
        host.run_tick();
    }
    expect(far.welcomes.size() == 1 && far.refusals == 1 && far.listed == 1 && far.denied == 1,
           "requests and messages are written to bytes and read back");
    expect(late->ahead.get_stats().mismatches == 0 && late->ahead.get_stats().confirmed > 240 &&
               late->lag.get_traffic().unreadable == 0,
           "a client that joins while a character runs starts from the host's state");
    if (far.welcomes.empty()) {
        return;
    }
    asks.emplace_back(game::SetMode{.seat = 1, .mode = sim::kFlying, .on = true});
    for (int tick = 0; tick < 30; ++tick) {
        far.run_both(host, {{1, {.buttons = sim::kJump}}});
    }
    asks.emplace_back(game::MoveCharacter{.seat = 1, .feet = far.welcomes.front().start});
    for (int tick = 0; tick < 30; ++tick) {
        far.run_both(host, {{1, {.move_x = 127}}});
    }
    asks.emplace_back(game::Leave{.seat = 1});
    for (int tick = 0; tick < 30; ++tick) {
        far.run_both(host);
    }
    const session::PredictionStats stats = far.ahead.get_stats();
    const session::LaggedLink::Traffic& crossed = far.lag.get_traffic();
    expect(crossed.unreadable == 0 && crossed.messages > 1000 && stats.mismatches == 0 &&
               stats.confirmed > 300 && far.ahead.get_simulation() != nullptr &&
               far.ahead.get_simulation()->get_characters().empty(),
           "a simulation that gets only bytes matches the host on every tick");
    session::MessageReader reading("");
    // Only sent in a world, so the dungeon does not cover it.
    const session::HostMessage gone = game::SiteHidden{.number = 4};
    const std::optional<session::HostMessage> back = reading.decode(session::encode_message(gone));
    expect(back && std::holds_alternative<game::SiteHidden>(*back) &&
               std::get<game::SiteHidden>(*back).number == 4 && !reading.decode("not a record") &&
               !session::decode_client_message(session::encode_message(gone)) &&
               session::encode_message(session::HostMessage(game::WorldInfo{})).empty(),
           "bytes that are not a request or a message are refused");
}

// A made-up network that delays and loses packets. Its choices come from a
// fixed seed, so every run is the same.
struct Wires {
    struct Crossing {
        std::uint64_t due = 0;
        net::Address from;
        std::string bytes;
    };

    // Out of a thousand packets. `jitter` is the most ticks added to a packet's
    // one.
    std::uint64_t loss = 0;
    std::uint64_t jitter = 0;
    std::uint64_t now = 0;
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

// A client on another machine. Everything from the host comes over the
// transport.
struct Elsewhere {
    Elsewhere(Wires& wires, const net::Address& at, const net::Address& host)
        : joining(std::make_unique<End>(wires, at), host, "", at.ip,
                  net::make_key_pair(net::generate_random_key())),
          ahead(joining.get_link()) {}

    void run_tick(const std::map<session::Seat, sim::Input>& asked = {}) {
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

void check_transport() {
    const game::Recipe recipe = game::make_first_dungeon_recipe();
    std::optional<game::Level> made = game::make_level(recipe, {});
    if (!made) {
        expect(false, "the first dungeon is generated, for clients on other machines");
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
        one.run_tick({{1, first}});
        if (two_there) {
            two.run_tick({{1, second}});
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
        turn(walk_square(tick, 25), walk_square(tick + 40, 30));
    }
    const session::PredictionStats first = one.ahead.get_stats();
    const session::PredictionStats second = two.ahead.get_stats();
    expect(one.welcomes.size() == 1 && two.welcomes.size() == 1 && host.count_players() == 2 &&
               hosting.count_clients() == 2,
           "two clients connect to a host, and a player of each joins");
    expect(first.mismatches == 0 && second.mismatches == 0 && first.confirmed > 400 &&
               second.confirmed > 400 && first.rollbacks > 0 &&
               one.joining.count_unreadable() == 0 && two.joining.count_unreadable() == 0 &&
               one.ahead.get_simulation() != nullptr &&
               one.ahead.get_simulation()->get_characters().size() == 2,
           "each client has the other's character, and matches the host");
    for (int tick = 0; tick < 240; ++tick) {
        wires.now += 1;
        two.run_tick({{1, walk_square(tick, 30)}});
        hosting.receive();
        host.run_tick();
        hosting.send();
    }
    for (int tick = 0; tick < 120; ++tick) {
        turn(walk_square(tick, 25), walk_square(tick + 40, 30));
    }
    expect(one.ahead.get_stats().mismatches == 0 &&
               host.get_simulation().get_tick() - one.ahead.get_stats().confirmed < 20,
           "a client that was silent for a few seconds catches up");
    // After ten seconds of silence, the client's players leave.
    two_there = false;
    for (int tick = 0; tick < 700; ++tick) {
        turn(walk_square(tick, 25), {});
    }
    expect(host.count_players() == 1 && hosting.count_clients() == 1 &&
               one.ahead.get_stats().mismatches == 0 &&
               one.ahead.get_simulation()->get_characters().size() == 1,
           "the players of a client that leaves are removed, and the other client sees it");
}

void check_flying() {
    session::Server host(game::create_host(make_floor_level(), std::nullopt, nullptr, false));
    Follower follower(host);
    static_cast<void>(receive_all(host));
    const Heard first =
        send_request(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    const Heard second =
        send_request(host, game::Join{.seat = 2, .character = std::nullopt, .name = {}});
    if (first.welcomes.empty() || second.welcomes.empty()) {
        expect(false, "two players join a level, one of whom will fly");
        return;
    }
    const sim::CharacterId walker = first.welcomes.front().character;
    const sim::CharacterId flier = second.welcomes.front().character;
    const sim::Simulation& simulation = host.get_simulation();
    const world::Position from = simulation.get_character(walker).feet;
    // This is 1.2 m east of the walker, who walks east through it.
    const world::Position stood = simulation.get_character(flier).feet;
    static_cast<void>(
        send_request(host, game::SetMode{.seat = 2, .mode = sim::kFlying, .on = true}));
    for (int tick = 0; tick < 60; ++tick) {
        host.get_link()->to_host.emplace_back(session::Input{.seat = 1, .input = {.move_x = 127}});
        host.run_tick();
    }
    expect(world::get_offset(from, simulation.get_character(walker).feet).x > 3.0F &&
               measure_distance(simulation.get_character(flier).feet, stood) < 0.01F,
           "a flying character collides with nobody and does not fall");
    for (int tick = 0; tick < 60; ++tick) {
        host.get_link()->to_host.emplace_back(
            session::Input{.seat = 2, .input = {.buttons = sim::kJump}});
        host.run_tick();
    }
    const float risen = world::get_offset(stood, simulation.get_character(flier).feet).y;
    expect(std::abs(risen - sim::kFlySpeed) < 0.5F && follower.is_in_step(host),
           "a flying character rises at the flying speed, and the follower matches");
    static_cast<void>(
        send_request(host, game::SetMode{.seat = 2, .mode = sim::kFlying, .on = false}));
    for (int tick = 0; tick < 240; ++tick) {
        host.run_tick();
    }
    expect(std::abs(world::get_offset(stood, simulation.get_character(flier).feet).y) < 0.1F &&
               follower.is_in_step(host),
           "a character that stops flying falls to the ground");
    const world::Position down = world::add_offset(stood, {0.0F, 0.0F, 3.0F});
    static_cast<void>(send_request(host, game::MoveCharacter{.seat = 2, .feet = down}));
    expect(measure_distance(simulation.get_character(flier).feet, down) < 0.01F,
           "a character can be moved to any place");
    host.run_tick();
    expect(follower.is_in_step(host) && follower.ticks == 361,
           "the follower has the moved character in the same place");
}

// Takes every message off the link.
std::size_t count_looks(session::Link& link) {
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

// A look is not part of the simulation. The host passes it on to the clients
// that hold the player's part, when it changes.
void check_looks() {
    session::Server host(game::create_host(make_floor_level(), std::nullopt, nullptr, false));
    static_cast<void>(receive_all(host));
    const Heard in =
        send_request(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    if (in.welcomes.empty()) {
        expect(false, "a player joins a level, to look at an object");
        return;
    }
    const world::Position at =
        host.get_simulation().get_character(in.welcomes.front().character).feet;
    const world::Position eye = world::add_offset(at, {1.2345F, 2.5F, -4.0F});
    expect(measure_distance(game::get_position(game::make_spot(eye)), eye) < 0.004F,
           "a sent position is accurate to 1/256 m on each axis");
    game::Look look{
        .eye = game::make_spot(eye),
        .aim = game::make_spot(at),
        .extra_fov = 120,
        .behind_portal = false,
        .jumped = true,
    };
    static_cast<void>(send_request(host, session::LookUpdate{.seat = 1, .look = look}));
    host.run_tick();
    host.get_link()->to_host.emplace_back(session::Follow{.resend = false});
    // This client's player starts beside the first, so it should be sent the
    // same look.
    const std::shared_ptr<session::Link> other = host.connect();
    other->to_host.emplace_back(session::Follow{.resend = false});
    other->to_host.emplace_back(game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    host.run_tick();
    std::vector<session::CharacterLook> began;
    std::size_t others = 0;
    session::MessageReader reading("");
    bool as_bytes = true;
    const auto take = [&] {
        others += count_looks(*other);
        std::vector<session::CharacterLook> looks;
        std::deque<session::HostMessage>& told = sort_messages(host.get_link()).following;
        for (; !told.empty(); told.pop_front()) {
            const session::HostMessage& each = told.front();
            if (const auto* start = std::get_if<session::FollowStarted>(&each)) {
                began = start->looks;
            } else if (const auto* ticked = std::get_if<session::TickUpdate>(&each)) {
                looks.insert(looks.end(), ticked->looks.begin(), ticked->looks.end());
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
           "a new client is told how its players look, once until it changes");
    look.aim = game::make_spot(world::add_offset(at, {0.5F, 0.0F, 0.0F}));
    look.jumped = false;
    const std::uint64_t hash = host.get_simulation().hash();
    static_cast<void>(send_request(host, session::LookUpdate{.seat = 1, .look = look}));
    expect(host.get_simulation().hash() == hash, "how a player looks does not change the world");
    host.run_tick();
    const std::vector<session::CharacterLook> changed = take();
    host.run_tick();
    expect(changed.size() == 1 && changed.front().look == look && take().empty() && as_bytes,
           "a changed look is sent once with the next tick, and is read back from bytes");
    expect(host.count_players() == 2 && others == 2,
           "a client is told how a player near its own looks, at first and after each change");
    const Heard gone = send_request(host, game::Leave{.seat = 1});
    const Heard nobody = send_request(host, game::Leave{.seat = 1});
    expect(gone.left.size() == 1 && gone.left.front().seat == 1 && nobody.left.empty(),
           "a player who leaves is told so, and an empty seat is not");
}

void check_level() {
    session::Server host(game::create_host(make_floor_level(), std::nullopt, nullptr, false));
    Follower early(host);
    expect(receive_all(host).worlds == 1, "the host sends the world first");
    const Heard first =
        send_request(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}});
    const Heard second =
        send_request(host, game::Join{.seat = 2, .character = std::nullopt, .name = {}});
    expect(first.welcomes.size() == 1 && second.welcomes.size() == 1 &&
               first.welcomes.front().number == 1 && second.welcomes.front().number == 2 &&
               first.welcomes.front().seat == 1 && second.welcomes.front().seat == 2 &&
               first.welcomes.front().character != second.welcomes.front().character,
           "two players join, each with a new character, a seat and a number");
    if (first.welcomes.empty() || second.welcomes.empty()) {
        return;
    }
    const sim::CharacterId walker = first.welcomes.front().character;
    const sim::CharacterId stander = second.welcomes.front().character;
    expect(
        send_request(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}})
                    .refused.size() == 1 &&
            send_request(host, game::Join{.seat = 3, .character = 2, .name = {}}).refused.size() ==
                1 &&
            host.count_players() == 2,
        "a taken seat and an unknown character are refused");

    // They start 1.2 m apart. The first walks into the second, and then the
    // second walks away.
    const world::Position stood = host.get_simulation().get_character(stander).feet;
    for (int tick = 0; tick < 90; ++tick) {
        host.get_link()->to_host.emplace_back(session::Input{.seat = 1, .input = {.move_x = 127}});
        host.run_tick();
    }
    const float short_of =
        world::get_offset(host.get_simulation().get_character(walker).feet, stood).x;
    expect(short_of > (2.0F * sim::kCharacterRadius) - 0.01F && short_of < 0.9F &&
               measure_distance(stood, host.get_simulation().get_character(stander).feet) < 0.01F,
           "each character follows its own player's input, and one blocks another");
    Follower late(host, true);
    const world::Position waited = host.get_simulation().get_character(walker).feet;
    for (int tick = 0; tick < 60; ++tick) {
        host.get_link()->to_host.emplace_back(session::Input{.seat = 2, .input = {.move_x = 127}});
        host.run_tick();
    }
    // The first was still pushing, so it may slide a little.
    expect(world::get_offset(stood, host.get_simulation().get_character(stander).feet).x > 4.0F &&
               measure_distance(waited, host.get_simulation().get_character(walker).feet) < 0.5F,
           "a character without input comes to rest");
    static_cast<void>(send_request(host, game::Leave{.seat = 1}));
    expect(host.count_players() == 1 &&
               send_request(host, game::Join{.seat = 1, .character = std::nullopt, .name = {}})
                       .welcomes.size() == 1,
           "a player who leaves is removed, and the seat is free again");
    // Requests that only a broken client would make.
    const sim::CharacterId back = host.get_simulation().get_characters().front();
    const world::Position stands = host.get_simulation().get_character(back).feet;
    world::Position nowhere = stands;
    nowhere.offset.x = std::numeric_limits<float>::quiet_NaN();
    const std::size_t before = host.count_players();
    expect(
        send_request(host, game::Join{.seat = 7, .character = ~std::uint64_t{0}, .name = {}})
                    .refused.size() == 1 &&
            send_request(host, game::Join{.seat = 7, .character = 0, .name = {}}).refused.size() ==
                1 &&
            host.count_players() == before,
        "a character number that is not saved is refused");
    static_cast<void>(send_request(host, game::MoveCharacter{.seat = 1, .feet = nowhere}));
    static_cast<void>(send_request(host, game::MoveCharacter{.seat = 2, .feet = nowhere}));
    expect(measure_distance(stands, host.get_simulation().get_character(back).feet) < 0.001F,
           "a character with an impossible position is not placed there");
    host.run_tick();
    expect(early.is_in_step(host) && late.is_in_step(host) && early.ticks == 151 &&
               late.ticks == 61,
           "a simulation that gets only the host's messages matches it on every tick");
}

// The host's answers to a client that is not its own.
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

// Opens a world twice, with nothing saved in between.
void check_unsaved_world(const std::shared_ptr<const land::MapLand>& map,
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
    expect(again && again->state.realm == realm, "a new world opens as the same world again");
}

void check_accounts(const std::shared_ptr<const land::MapLand>& map,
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
            expect(false, "a world is created, for accounts");
            return;
        }
        session::Server host(
            game::create_host(std::move(opened->level), std::move(opened->state), map, false));
        const std::shared_ptr<session::Link> one = host.connect();
        const std::shared_ptr<session::Link> two = host.connect();
        const Answered first = ask(host, *one, {});
        expect(first.accounts && first.accounts->enabled &&
                   ask(host, *host.get_link(), {}).accounts.value_or(game::AccountsInfo()).enabled,
               "a host with a saved world tells every client that it has accounts");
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
               "a seat that has not logged in has no characters and cannot join");
        // To a client, a host with the same realm but another key is another
        // realm.
        const account::HostKey here{1};
        const account::HostKey there{2};
        expect(account::make_client_realm(realm, here) == account::make_client_realm(realm, here) &&
                   account::make_client_realm(realm, here) !=
                       account::make_client_realm(realm, there) &&
                   account::make_client_realm(realm, here) != realm,
               "a client sees a different realm for each host key");
        ann = account::make_proof(realm, "ann", "a password of ann's");
        // The host only compares proofs, so any will do.
        const account::Proof bob{7, 7, 7};
        const Answered made =
            ask(host, *one, {game::Login{.seat = 1, .name = "Ann", .proof = ann}});
        expect(made.logged_in && made.logged_in->name == "ann" && made.logged_in->seat == 1 &&
                   ask(host, *two, {game::Login{.seat = 1, .name = "x", .proof = bob}}).denied == 1,
               "an unknown name creates an account, and an invalid name is refused");
        const Answered joined = ask(host, *one,
                                    {
                                        game::Join{.seat = 1, .character = {}, .name = "Ann"},
                                        game::ListCharacters{.seat = 1},
                                    });
        expect(joined.welcomes.size() == 1 && joined.listed && joined.listed->size() == 1 &&
                   joined.listed->front().name == "Ann",
               "an account's player joins with a new character, which belongs to the account");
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
               "another account cannot see or play that character, or use its name");
        // A second player on the same machine, with an account of their own.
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
               "two seats of one client have their own accounts, and a character belongs to its "
               "account on any client");
        const account::Proof wrong{9};
        expect(
            ask(host, *one, {game::Login{.seat = 2, .name = "ann", .proof = ann}}).denied == 1 &&
                ask(host, *one, {game::Login{.seat = 3, .name = "bob", .proof = wrong}}).denied ==
                    1 &&
                ask(host, *one, {game::ListCharacters{.seat = 2}}).listed.value_or({}).size() == 1,
            "a seat in use cannot log in to another account");
        // Logs in and leaves without joining.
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
               "a seat that leaves before playing is logged out too");
        const sim::CharacterId who = joined.welcomes.front().character;
        static_cast<void>(
            ask(host, *one, {game::SetMode{.seat = 1, .mode = sim::kFlying, .on = true}}));
        expect(host.get_simulation().get_character(who).modes == 0,
               "an account without permission cannot fly");
        // The host's own player also logs in, and may fly.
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
               "a player on the host itself logs in too, and may fly");
        host.run_tick();
    }
    std::optional<game::OpenedWorld> again = game::open_world(*map, setup);
    if (!again) {
        expect(false, "the world with accounts is opened again");
        return;
    }
    // Makes the account an admin, as the store tool would.
    account::Account kept;
    const std::optional<std::string> bytes = again->state.store->get(account::make_key("ann"));
    const std::optional<record::Value> value = bytes ? record::read_cbor(*bytes) : std::nullopt;
    expect(value && record::read_value(*value, kept) && kept.characters == std::vector{anns} &&
               again->state.realm == realm,
           "the world keeps the account, its characters and the realm");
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
           "logging in again needs the right password");
    const Answered joined =
        ask(host, *link, {game::Join{.seat = 1, .character = anns, .name = {}}});
    if (joined.welcomes.empty()) {
        expect(false, "an account's player joins with the saved character");
        return;
    }
    const sim::CharacterId who = joined.welcomes.front().character;
    static_cast<void>(
        ask(host, *link, {game::SetMode{.seat = 1, .mode = sim::kFlying, .on = true}}));
    expect(host.get_simulation().get_character(who).modes == sim::kFlying,
           "an account with permission can fly");
    // After two wrong proofs, every attempt on the account must wait a second,
    // from any connection.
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
           "wrong passwords cause a wait for everyone who tries that account, and the right one "
           "works after it");
}

// The objects on the ground other than characters, each as "ID KIND ".
std::vector<std::string> describe_objects(const sim::Simulation& simulation) {
    std::vector<std::string> objects;
    for (const sim::ObjectInfo& object : simulation.get_objects()) {
        if (object.owner == 0 && !sim::is_character(object.id)) {
            objects.push_back(std::format("{} {} ", object.id, object.kind));
        }
    }
    return objects;
}

// In the same form as describe_objects.
std::vector<std::string> describe_saved_objects(store::Store& store) {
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

// Changes a player's record: its character is healthy and holds a key.
void keep_held(store::Store& store, sim::CharacterId holder) {
    const sim::Object key = {
        .id = sim::ObjectId{1} << 62U,
        .kind = "key",
        .owner = holder,
        .position = {},
        .values = {{"lock", 9.0}},
        .velocity = {},
    };
    const std::string name = std::format("player/{:010}", holder);
    const std::optional<std::string> bytes = store.get(name);
    const std::optional<record::Value> value = bytes ? record::read_cbor(*bytes) : std::nullopt;
    const record::Map* saved = value ? value->get_if<record::Map>() : nullptr;
    if (!value || saved == nullptr) {
        expect(false, "a player who left has a record");
        return;
    }
    sim::CharacterObjects character;
    if (!record::read_value(*value, character) || character.character.id != holder ||
        !character.held_objects.empty()) {
        expect(false, "a player's record has their character, which holds nothing");
        return;
    }
    sim::set_value(character.character.values, "health", 3.0);
    record::Map player = *saved;
    player.set("character", record::make_value(character.character));
    player.set("held_objects", record::make_value(std::vector<sim::Object>{key}));
    store::Batch batch;
    batch.put(name, record::write_cbor(record::Value(std::move(player))));
    store.write(std::move(batch));
}

bool is_healthy(const sim::Simulation& simulation, sim::CharacterId who) {
    const sim::Value* health = simulation.get_value(who, "health");
    const double* number = health != nullptr ? std::get_if<double>(health) : nullptr;
    return number != nullptr && *number == 3.0;
}

// The world's objects are saved by column. A character and what it holds are
// saved with its player.
void check_reopened_world(const std::shared_ptr<const land::MapLand>& map,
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
               "the objects of an opened world stay out of the simulation until someone is near");
        const std::vector<game::CharacterInfo> kept = log_in(host, 1, "ann")
                                                          ? request_characters(host, 1)
                                                          : std::vector<game::CharacterInfo>();
        expect(kept.size() == 3 && kept.at(0).name == "Ann" && kept.at(1).number == 2 &&
                   kept.at(2).name == "Cy O'Dell" && !kept.at(0).in_use &&
                   kept.at(1).seconds_played >= 6,
               "the account's characters are listed by name, and none is in use");
        const Heard back =
            send_request(host, game::Join{.seat = 1, .character = kHolder, .name = {}});
        expect(back.welcomes.size() == 1 &&
                   measure_distance(
                       left_at,
                       host.get_simulation().get_character(back.welcomes.front().character).feet) <
                       0.5F,
               "a character comes back where it left");
        host.run_tick();
        host.run_tick();
        const std::vector<std::string> near = describe_objects(host.get_simulation());
        expect(host.get_simulation().get_held_objects(kHolder).size() == 1 &&
                   is_healthy(host.get_simulation(), kHolder) && !near.empty() &&
                   std::ranges::includes(left_objects, near),
               "the character is as it was and holds what it held, and the objects near it are "
               "there");
        expect(follower.is_in_step(host) && follower.ticks == 2,
               "the follower gets the objects that wake up, and matches the host");
        static_cast<void>(send_request(host, game::Leave{.seat = 1}));
        host.run_tick();
        expect(host.get_simulation().get_objects().empty(),
               "when the character leaves, its objects go with it and the ones near it go to rest");
    }
    std::optional<game::OpenedWorld> once_more = game::open_world(*map, setup);
    if (!once_more) {
        expect(false, "the world is opened a third time");
        return;
    }
    const bool same = describe_saved_objects(*once_more->state.store) == left_objects;
    session::Server host(
        game::create_host(std::move(once_more->level), std::move(once_more->state), map, false));
    const bool in = log_in(host, 1, "ann") &&
                    send_request(host, game::Join{.seat = 1, .character = kHolder, .name = {}})
                            .welcomes.size() == 1;
    expect(same && in && host.get_simulation().get_held_objects(kHolder).size() == 1 &&
               is_healthy(host.get_simulation(), kHolder),
           "a character is saved with what it holds, and other objects by their columns");
}

// A recipe comes from another machine, which could send anything.
void check_recipes() {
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
           "a dungeon or land of an unsupported size is refused");
    expect(!made(world(0, 0, 11)) && !made(world(0, -4, 11)) && !made(world(0, 1'000'000, 11)) &&
               !made(world(0, 4, 0)) && !made(world(1'099'511'627'776, 4, 11)),
           "land with blocks of size zero, or with an impossible position, is refused");
}

void check_site_validation(const places::Placement& placed) {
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
    // A copy, because assign() overwrites the original.
    const world::Box storey = towers.site.tower.front();
    towers.site.tower.assign(1000, storey);
    expect(places::is_valid(placed.site) && !refused(placed) && refused(wide) && refused(far) &&
               refused(long_cut) && refused(towers),
           "a saved site is made again, and an impossible one is refused");
}

void check_world(const std::shared_ptr<const land::MapLand>& map, const std::filesystem::path& keep,
                 const char* map_path) {
    const game::WorldSetup setup = {
        .start = std::nullopt,
        .save_folder = keep,
        .block = 4,
        .levels = 11,
    };
    world::Position left_at;
    const auto count_of = [](const std::vector<std::string>& objects, std::string_view kind) {
        return std::ranges::count_if(objects, [&](const std::string& object) {
            return object.contains(std::format(" {} ", kind));
        });
    };
    {
        std::optional<game::OpenedWorld> opened = game::open_world(*map, setup);
        expect(opened.has_value(), "a world is created where there is none");
        if (!opened) {
            return;
        }
        session::Server host(game::create_host(
            std::move(opened->level), std::move(opened->state), map, false,
            game::make_world_recipe(true, game::kWorldStart, setup.block, setup.levels)));
        Follower early(host);
        Far far(host, {.delay = 2, .jitter = 1, .loss = 0.1F, .seed = 3},
                std::make_unique<session::MessageReader>(map_path));
        far.run_tick();
        static_cast<void>(receive_all(host));
        expect(send_request(host, game::Join{.seat = 1, .character = {}, .name = "Ann"})
                           .refused.size() == 1 &&
                   log_in(host, 1, "ann") && log_in(host, 2, "ann"),
               "a player on the host itself logs in before joining");
        const Heard first =
            send_request(host, game::Join{.seat = 1, .character = {}, .name = "Ann"});
        expect(
            first.welcomes.size() == 1 && first.welcomes.front().number == 1 &&
                first.welcomes.front().name == "Ann" && first.placed == 2,
            "the first player gets a new character with the requested name, and two sites near it");
        const Heard second =
            send_request(host, game::Join{.seat = 2, .character = {}, .name = "Bea"});
        expect(second.welcomes.size() == 1 && second.welcomes.front().number == 2 &&
                   second.placed == 0,
               "a second player gets a new character, and the same two sites");
        if (first.welcomes.empty() || second.welcomes.empty()) {
            return;
        }
        const sim::CharacterId one = first.welcomes.front().character;
        const sim::CharacterId two = second.welcomes.front().character;
        const float beside = measure_distance(host.get_simulation().get_character(one).feet,
                                              host.get_simulation().get_character(two).feet);
        expect(beside > 0.7F && beside < 2.0F, "the second player starts beside the first");
        for (int tick = 0; tick < 300; ++tick) {
            host.get_link()->to_host.emplace_back(
                session::Input{.seat = 2, .input = {.move_z = 127}});
            far.run_tick();
            host.run_tick();
        }
        left_at = host.get_simulation().get_character(two).feet;
        Follower late(host, true);
        static_cast<void>(send_request(host, game::Leave{.seat = 2}));
        const std::vector<game::CharacterInfo> all = request_characters(host, 1);
        expect(measure_distance(left_at, host.get_simulation().get_character(one).feet) > 20.0F &&
                   all.size() == 2 && all.at(0).in_use && !all.at(1).in_use &&
                   all.at(1).seconds_played == 5 && all.at(1).name == "Bea",
               "a player who left is listed as not playing, with the time played");
        expect(
            send_request(host, game::Join{.seat = 2, .character = 2, .name = {}}).refused.size() ==
                1,
            "the next player on that seat has to log in");
        const Heard back =
            log_in(host, 5, "ann")
                ? send_request(host, game::Join{.seat = 5, .character = 2, .name = {}})
                : Heard();
        expect(back.welcomes.size() == 1 && back.welcomes.front().number == 2 &&
                   back.welcomes.front().name == "Bea" &&
                   measure_distance(
                       left_at,
                       host.get_simulation().get_character(back.welcomes.front().character).feet) <
                       0.01F,
               "a player comes back with the same character in the same place, on any seat");
        const auto why = [&](const game::Join& join) {
            const Heard no = send_request(host, join);
            return no.refused.size() == 1 ? no.refused.front().reason : std::string("let in");
        };
        expect(
            log_in(host, 6, "ann") &&
                why({.seat = 6, .character = 1, .name = {}}) == game::JoinRefused::kPlaying &&
                why({.seat = 6, .character = 9, .name = {}}).empty() &&
                why({.seat = 6, .character = {}, .name = "ann"}) == game::JoinRefused::kNameTaken &&
                why({.seat = 6, .character = {}, .name = "bEA"}) == game::JoinRefused::kNameTaken &&
                why({.seat = 6, .character = {}, .name = "C3"}) == game::JoinRefused::kNoName &&
                why({.seat = 6, .character = {}, .name = ""}) == game::JoinRefused::kNoName &&
                send_request(host, game::Join{.seat = 6, .character = {}, .name = " Cy O'Dell "})
                        .welcomes.size() == 1,
            "a character in use, another account's character, a taken name and an invalid name are "
            "each refused with the right reason, and a new name is accepted");
        for (int tick = 0; tick < 60; ++tick) {
            far.run_tick();
            host.run_tick();
        }
        const session::PredictionStats ahead = far.ahead.get_stats();
        expect(ahead.mismatches == 0 && ahead.confirmed > 300 &&
                   ahead.predicted > ahead.confirmed && far.lag.get_traffic().unreadable == 0,
               "a distant client without a player follows a world while sites are placed");
        expect(early.is_in_step(host) && late.is_in_step(host) && early.ticks == 360 &&
                   late.ticks == 60,
               "a simulation that follows a world matches the host");
    }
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
           "no site is loaded when the world opens, and the saved ones are there when needed");
    if (kept_first == nullptr) {
        return;
    }
    check_site_validation(kept_first->placement);
    bool taken = false;
    expect(!game::open_world(*map, setup, &taken) && taken,
           "a world that is open cannot be opened by another host");
    const std::vector<std::string> left_objects = describe_saved_objects(*again->state.store);
    expect(count_of(left_objects, "baddie") == 3 && count_of(left_objects, "door") >= 2 &&
               count_of(left_objects, "key") == count_of(left_objects, "door"),
           "a world saves a baddie for each new character, and the keys and doors of its sites");
    check_reopened_world(map, setup, std::move(*again), left_objects, left_at);
}

void check_held_parts(const std::shared_ptr<const land::MapLand>& map) {
    const game::WorldSetup setup = {
        .start = std::nullopt,
        .save_folder = std::nullopt,
        .block = 4,
        .levels = 11,
    };
    std::optional<game::OpenedWorld> opened = game::open_world(*map, setup);
    if (!opened) {
        expect(false, "a world that is not saved is created");
        return;
    }
    const world::Position start = opened->level.start;
    // A portal near the start leads here.
    const world::Position far_east = world::add_offset(start, {3000.0F, 0.0F, 0.0F});
    opened->level.portals.push_back({
        .position = world::add_offset(start, {8.0F, 0.0F, 0.0F}),
        .facing = 0,
        .to = far_east,
        .quarter_turns = 0,
    });
    session::Server host(
        game::create_host(std::move(opened->level), std::move(opened->state), map, false));
    // Two clients with one player each, and a third with a slow link whose
    // player stays at the start.
    Follower mine(host);
    Follower theirs(host.connect(true), true);
    Far far(host, {.delay = 2, .jitter = 1, .loss = 0.1F, .seed = 9});
    const Heard joined = send_request(host, game::Join{.seat = 1, .character = {}, .name = "Ann"});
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
            far.run_tick();
            host.run_tick();
        }
    };
    const auto put = [&](const world::Position& feet) {
        theirs.link->to_host.emplace_back(game::MoveCharacter{.seat = 1, .feet = feet});
        ticks(2);
    };
    ticks(30);
    expect(far.welcomes.size() == 1 && mine.is_in_step(host) && theirs.is_in_step(host) &&
               mine.has_character(two) && theirs.has_character(one) && theirs.has_all(host),
           "the clients of two players near each other both have the whole simulation");

    put(world::add_offset(start, {-3000.0F, 0.0F, 0.0F}));
    expect(mine.apply_messages(host) && theirs.apply_messages(host),
           "one of the two is moved far away");
    mine.asked_of.clear();
    theirs.asked_of.clear();
    const game::Look look{
        .eye = game::make_spot(world::add_offset(start, {0.0F, 3.0F, -5.0F})),
        .aim = game::make_spot(start),
        .extra_fov = 0,
        .behind_portal = false,
        .jumped = false,
    };
    static_cast<void>(send_request(host, session::LookUpdate{.seat = 1, .look = look}));
    ticks(60, {.move_z = 127});
    const bool apart_now =
        std::ranges::none_of(mine.replica->get_held_parts(), [&](game::PartId part) {
            return std::ranges::binary_search(theirs.replica->get_held_parts(), part);
        });
    expect(mine.apply_messages(host) && theirs.apply_messages(host) && apart_now &&
               !mine.replica->get_held_parts().empty() && !theirs.replica->get_held_parts().empty(),
           "when the players are far apart, each client has its own player's part and matches the "
           "host there");
    expect(mine.has_character(one) && !mine.has_character(two) && theirs.has_character(two) &&
               !theirs.has_character(one) && !mine.asked_of.contains(two) &&
               !theirs.asked_of.contains(one) && mine.looks_of.contains(one) &&
               !theirs.looks_of.contains(one),
           "each client is told nothing about the other's character or how its player looks");
    expect(!mine.has_all(host) && !theirs.has_all(host), "only the host has both parts");

    put(world::add_offset(host.get_simulation().get_character(one).feet, {300.0F, 0.0F, 0.0F}));
    ticks(10);
    expect(
        mine.is_in_step(host) && theirs.is_in_step(host) && mine.has_character(two) &&
            theirs.has_character(one) && theirs.looks_of.contains(one),
        "when the players are near again, each client has both parts and the other player's look");

    put(world::add_offset(far_east, {0.0F, 0.0F, 6.0F}));
    ticks(10);
    const world::Position before = host.get_simulation().get_character(one).feet;
    expect(mine.is_in_step(host) && theirs.apply_messages(host) && mine.has_character(two) &&
               measure_distance(before, host.get_simulation().get_character(two).feet) > 2000.0F,
           "a client also has what is on the far side of a portal near its player");
    const session::PredictionStats before_portal = far.ahead.get_stats();
    // The second player visits and goes back. Then the first walks through the
    // portal.
    put(world::add_offset(start, {4.0F, 0.0F, 3.0F}));
    put(world::add_offset(far_east, {0.0F, 0.0F, 6.0F}));
    expect(mine.is_in_step(host) && theirs.apply_messages(host),
           "a character that moves from one part to another is in the new part");
    static_cast<void>(send_request(host, game::MoveCharacter{
                                             .seat = 1,
                                             .feet = world::add_offset(start, {4.0F, 0.0F, 0.0F}),
                                         }));
    ticks(120, {.move_x = 127});
    expect(host.get_simulation().count_portals_used(one) == 1 &&
               measure_distance(host.get_simulation().get_character(one).feet,
                                host.get_simulation().get_character(two).feet) < 100.0F,
           "the player goes in at one portal and comes out at the other");
    expect(mine.apply_messages(host) && theirs.apply_messages(host) && mine.has_character(two) &&
               theirs.has_character(one),
           "each client matches the host in its parts, before and after the portal");
    const session::PredictionStats ahead = far.ahead.get_stats();
    expect(ahead.mismatches == 0 && before_portal.mismatches == 0 && ahead.confirmed > 200 &&
               ahead.predicted > ahead.confirmed && ahead.rollbacks > 0 &&
               far.ahead.get_simulation() != nullptr &&
               far.ahead.get_simulation()->has_character(one) &&
               far.ahead.get_simulation()->has_character(two),
           "a distant client predicts correctly while it gains and loses parts");
}

// Waits some ticks, sends the world the request it carries, and is gone.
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

// Only a rule of the simulation can change what is placed, so these checks add
// objects that do.
void check_placement_changes(const std::shared_ptr<const land::MapLand>& map,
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
            expect(false, "a world is created, to change its sites");
            return;
        }
        const world::Position by = world::add_offset(opened->level.start, {3.0F, 0.0F, 3.0F});
        // One replaces the first site after a second, and the other removes the
        // second site a second later.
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
        static_cast<void>(receive_all(host));
        // The planner may place more sites meanwhile, so this follows what the
        // host says.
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
            told(log_in(host, 1, "ann")
                     ? send_request(host, game::Join{.seat = 1, .character = {}, .name = "Ann"})
                     : Heard());
        expect(first.welcomes.size() == 1 && there.contains(1) && there.contains(2),
               "a player joins a world, and two sites are placed ahead");
        const auto ticks = [&](int count) {
            for (int tick = 0; tick < count; ++tick) {
                host.run_tick();
            }
            return told(receive_all(host));
        };
        const Heard before = ticks(30);
        expect(follower.is_in_step(host) && follower.has_sites(there) &&
                   std::ranges::count(before.sites, 1U) == 0 && before.gone.empty(),
               "the follower has the sites over its parts, and is told nothing else about them");
        const Heard changed = ticks(60);
        expect(std::ranges::count(changed.sites, 1U) == 1 && changed.gone.empty() &&
                   follower.is_in_step(host) && follower.has_sites(there),
               "a rule changes a site, and a client that sees it gets the new version");
        const Heard taken = ticks(60);
        expect(taken.gone == std::vector<std::uint32_t>{2} && !there.contains(2) &&
                   follower.is_in_step(host) && follower.has_sites(there),
               "a rule removes a site, and a client that sees it and the follower both lose it");
        sites_left = there.size();
    }
    std::optional<game::OpenedWorld> again = game::open_world(*map, setup);
    if (!again) {
        expect(false, "the world is opened again after its sites changed");
        return;
    }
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
           "the changed site is saved with its changes, and the removed one is not saved");
    // No column may still list the site that was removed.
    std::size_t over_taken = 0;
    std::size_t over_any = 0;
    again->state.store->scan("column_site/", [&](std::string_view key, std::string_view) {
        over_any += 1;
        over_taken += key.ends_with("/0000000002") ? 1 : 0;
        return true;
    });
    expect(over_any >= sites_left && over_taken == 0,
           "each saved site is listed under the columns it covers, and a removed one under none");
    expect(places.get_next_number() >= 3, "the number of a removed site is not used again");
    const std::vector<std::string> objects = describe_saved_objects(*again->state.store);
    const auto count_of = [&](std::string_view kind) {
        return static_cast<std::size_t>(
            std::ranges::count_if(objects, [&](const std::string& object) {
                return object.contains(std::format(" {} ", kind));
            }));
    };
    std::size_t locks = 0;
    for (const auto& [number, site] : places.get_sites()) {
        locks += static_cast<std::size_t>(
            std::ranges::count(site.dungeon.objects, "door", &world::LevelObject::kind));
    }
    expect(one != nullptr && locks > 0 && count_of("door") == locks && count_of("key") == locks &&
               count_of("site") == places.get_sites().size() && count_of("asks") == 0,
           "the changed site has its new keys, doors and site object, and none of the old ones");
}

// A world for a planner, with one player who stands still.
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

void check_planner(const std::shared_ptr<const land::MapLand>& map,
                   const std::filesystem::path& folder) {
    const std::optional<game::OpenedWorld> opened = game::open_world(
        *map, {.start = std::nullopt, .save_folder = std::nullopt, .block = 4, .levels = 11});
    if (!opened || !opened->level.land) {
        expect(false, "the check has land for a planner to use");
        return;
    }
    const world::Land& land = *opened->level.land;
    const auto script = [&](std::string_view step) {
        std::filesystem::path file = folder / "planner.luau";
        std::ofstream(file) << "return { step = function(player, world)\n" << step << "\nend }\n";
        return file;
    };
    // Tries every spot twice. Most overlap a site that has just been placed.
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
           "a planner places nothing where something was placed after it searched");

    // One script raises an error, and the other does not exist.
    Stood failing(land, opened->level.start);
    game::Planner fails(failing, script("world:find({ 'castle' }, player.at, 400, 550)"));
    game::Planner none(failing, folder / "not_there.luau");
    for (int tick = 0; tick < 700; ++tick) {
        fails.run_tick();
        none.run_tick();
    }
    expect(fails.run_turns_for(1) == 0 && none.run_turns_for(1) == 0 &&
               failing.get_placed_sites().get_sites().empty(),
           "a planner with a broken or missing script places nothing");

    // The player leaves during the search.
    Stood leaving(land, opened->level.start);
    game::Planner left(leaving, script(R"(
        world:place(world:find({ "dungeon" }, player.at, 400, 550)[1])
    )"));
    left.run_tick();
    left.remove_player(1);
    expect(leaving.get_placed_sites().get_sites().empty(),
           "a planner's turn does nothing when its player leaves");
}

// Progress comes from the object that stands for a site, which sees a player go
// in and come out.
void check_player_progress(const std::shared_ptr<const land::MapLand>& map,
                           const std::filesystem::path& keep) {
    const game::WorldSetup setup = {
        .start = std::nullopt,
        .save_folder = keep,
        .block = 4,
        .levels = 11,
    };
    std::optional<game::OpenedWorld> opened = game::open_world(*map, setup);
    if (!opened) {
        expect(false, "a world is created, for a player to finish sites in");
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
        told(receive_all(host));
    };
    const auto put = [&](const world::Position& feet) {
        told(send_request(host, game::MoveCharacter{.seat = 1, .feet = feet}));
        ticks(3);
    };
    const auto done = [&] {
        const std::vector<game::CharacterInfo> all = request_characters(host, 1);
        return all.size() == 1 ? all.front().sites_finished : std::size_t{99};
    };
    if (log_in(host, 1, "ann")) {
        told(send_request(host, game::Join{.seat = 1, .character = {}, .name = "Ann"}));
    }
    ticks(10);
    if (!sites.contains(1) || !sites.contains(2)) {
        expect(false, "a player joins a world with two sites near");
        return;
    }
    const places::Site first = sites.at(1);
    const places::Site second = sites.at(2);
    const auto way_out = [](const places::Site& site) {
        return world::add_offset(world::make_position(site.cutting.exit), {0.5F, 0.5F, 0.0F});
    };
    put(way_out(first));
    put(way_out(second));
    ticks(90);
    expect(sites.size() == 2 && done() == 0,
           "a player who reaches a way out from outside has not finished the site, and two "
           "unfinished sites are enough");
    put(world::add_offset(dungeon::get_entrance(second.envelope), {2.0F, 0.5F, 0.0F}));
    // Just inside the second dungeon. The search for another site runs on other
    // threads, so wait for it.
    const timing::Deadline deadline(std::chrono::seconds(5));
    while (sites.size() < 3 && !deadline.has_passed()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        ticks(1);
    }
    expect(sites.size() == 3 && done() == 0 && follower.is_in_step(host),
           "entering either dungeon makes the planner place another site");
    put(way_out(second));
    expect(done() == 1 && follower.is_in_step(host),
           "leaving through the way out finishes the site, in any order");
}

// A client is shown a site whole when a player is near enough to go in, its
// outside from further off, and nothing beyond that.
void check_site_range(const std::shared_ptr<const land::MapLand>& map) {
    const game::WorldSetup setup = {
        .start = std::nullopt,
        .save_folder = std::nullopt,
        .block = 4,
        .levels = 11,
    };
    std::optional<game::OpenedWorld> opened = game::open_world(*map, setup);
    if (!opened) {
        expect(false, "a world is created, for a player to go near sites and away from them");
        return;
    }
    const world::Position start = opened->level.start;
    session::Server host(
        game::create_host(std::move(opened->level), std::move(opened->state), map, false));
    Follower follower(host);
    std::map<std::uint32_t, places::Site> shown;
    std::map<std::uint32_t, bool> whole;
    // Counts the times the first site was sent.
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
    const Heard joined =
        told(send_request(host, game::Join{.seat = 1, .character = {}, .name = "Ann"}));
    if (joined.welcomes.size() != 1 || !shown.contains(1) || !shown.contains(2)) {
        expect(false, "a player joins a world, and sees the two sites ahead");
        return;
    }
    const sim::CharacterId who = joined.welcomes.front().character;
    const places::Site first = shown.at(1);
    // The distance to a site, seen from above, in metres.
    const auto off = [&](const places::Site& site) {
        const world::Box extent = places::get_site_area(site);
        const world::Cell at = world::get_cell(host.get_simulation().get_character(who).feet);
        const int east = std::max({extent.low.x - at.x, at.x - (extent.low.x + extent.size.x), 0});
        const int south = std::max({extent.low.z - at.z, at.z - (extent.low.z + extent.size.z), 0});
        return std::hypot(east, south) / world::kCellsPerMetre;
    };
    const auto put = [&](const world::Position& feet) {
        told(send_request(host, game::MoveCharacter{.seat = 1, .feet = feet}));
        for (int tick = 0; tick < 3; ++tick) {
            host.run_tick();
        }
        told(receive_all(host));
    };
    const auto as_near = [&] {
        return std::ranges::all_of(shown, [&](const auto& each) {
            return whole.at(each.first) == (off(each.second) <= 256.0);
        });
    };
    put(start);
    expect(as_near() && follower.is_in_step(host) && follower.has_sites(shown),
           "a client sees the sites near its player, whole ones only near enough to enter, and "
           "simulates those over its parts");
    put(world::add_offset(start, {-3000.0F, 0.0F, 0.0F}));
    expect(shown.empty() && follower.is_in_step(host) && follower.count_holes() == 0,
           "a client far from every site sees none and has none");
    const world::Position out = world::make_position(first.cutting.exit);
    put(world::add_offset(out, {-1000.0F, 0.5F, 0.0F}));
    expect(shown.contains(1) && !whole.at(1) && as_near() && follower.has_sites(shown),
           "a site that comes back into view is shown from outside again");
    put(world::add_offset(dungeon::get_entrance(first.envelope), {2.0F, 0.5F, 0.0F}));
    expect(shown.contains(1) && whole.at(1) && follower.is_in_step(host) &&
               follower.has_sites(shown) && follower.count_holes() >= 1,
           "a site is shown whole when the player reaches it, and is simulated too");
    // A site stays whole a little beyond the distance at which it became so.
    const int before = first_told;
    put(world::add_offset(out, {-300.0F, 0.5F, 0.0F}));
    const double little = off(first);
    const bool kept = shown.contains(1) && whole.at(1) && first_told == before;
    put(world::add_offset(out, {-600.0F, 0.5F, 0.0F}));
    expect(little > 256.0 && little < 384.0 && kept && shown.contains(1) && !whole.at(1) &&
               first_told == before + 1 && follower.is_in_step(host) && follower.has_sites(shown),
           "a whole site stays whole slightly further away than it became whole, and is then shown "
           "from outside");
}

int run(const char* map_path) {
    const physics::Runtime runtime;
    check_level();
    check_looks();
    check_recipes();
    check_resent_ticks();
    check_key_kept_on_leaving();
    check_shared_level();
    check_used_once();
    check_flying();
    check_prediction_alone();
    check_prediction_together();
    check_messages_as_bytes();
    check_transport();
    std::optional<land::Map> read = land::load_map(map_path);
    if (!read || !land::can_make_land(*read)) {
        std::println("FAILED: {} is not a map that can make land", map_path);
        return 1;
    }
    // Level, as in the game for now.
    const auto map = std::make_shared<const land::MapLand>(land::flatten(std::move(*read), 100));
    check::Folder keep("hostcheck");
    check_held_parts(map);
    check_world(map, keep.get_path(), map_path);
    keep.clear();
    check_unsaved_world(map, keep.get_path());
    keep.clear();
    check_placement_changes(map, keep.get_path());
    keep.clear();
    check_planner(map, keep.get_path());
    keep.clear();
    check_player_progress(map, keep.get_path());
    keep.clear();
    check_site_range(map);
    check_accounts(map, keep.get_path());
    return check::print_summary("ersatsz-hostcheck");
}

} // namespace

int main(int argc, char** argv) {
    return check::run_checks([&] {
        if (argc != 2) {
            std::println(stderr, "usage: ersatsz-hostcheck MAP");
            return 2;
        }
        return run(argv[1]);
    });
}
