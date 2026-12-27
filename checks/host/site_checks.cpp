#include "site_checks.h"

#include "admin.h"
#include "common/check.h"
#include "common/scripts.h"
#include "dungeon/generator.h"
#include "follower.h"
#include "game/host.h"
#include "game/messages.h"
#include "game/planner.h"
#include "heard.h"
#include "places/places.h"
#include "places/site.h"
#include "script/scripts.h"
#include "session/server.h"
#include "sim/sim.h"
#include "store/store.h"
#include "timing/timing.h"
#include "world/level.h"
#include "world/position.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace hostcheck {

using check::expect;

namespace {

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
    [[nodiscard]] double get_world_time() const override {
        return 0.0;
    }
    [[nodiscard]] bool has_kind(std::string_view kind) const override {
        return kind == "site";
    }
    places::SiteId add_site(std::string_view /*kind*/, const places::Placement& placement,
                            const places::Site& /*site*/) override {
        next_id_ += 1;
        placed_sites_.add(next_id_, placement);
        return next_id_;
    }

private:
    const world::Land& land_;
    places::PlacedSites placed_sites_;
    places::SiteId next_id_ = 0;
    places::Player player_;
    world::Position at_;
};

} // namespace

void check_planner(const std::shared_ptr<const land::MapLand>& map) {
    const std::optional<game::OpenedWorld> opened = game::open_world(
        *map, {.start = std::nullopt, .save_folder = std::nullopt, .block = 4, .levels = 11});
    if (!opened || !opened->level.land) {
        expect(false, "the check has land for a planner to use");
        return;
    }
    const world::Land& land = *opened->level.land;
    const auto script = [](std::string_view step) {
        script::Scripts scripts = *check::get_scripts();
        scripts["planner"] =
            std::format("return {{ step = function(player, world)\n{}\nend }}", step);
        return std::make_shared<const script::Scripts>(std::move(scripts));
    };
    // Tries every spot twice. Most overlap a site that has just been placed.
    Stood greedy(land, opened->level.start);
    game::Planner all(greedy, script(R"(
        local before = #world:find_near(player.at, 800)
        for _, spot in world:find({ "hall" }, player.at, 400, 550) do
            assert(not (world:place("site", spot) and world:place("site", spot)))
        end
        assert(#world:find_near(player.at, 800) >= before)
    )"),
                      check::get_dungeons());
    const int placed = all.run_turns_for(1);
    bool apart = true;
    for (const auto& [number, one] : greedy.get_placed_sites().get_sites()) {
        const world::Box& area = one.placement.area;
        const world::Cell high = area.low + area.size;
        apart = apart && greedy.get_placed_sites().find_in_area(area.low, high).size() == 1;
    }
    expect(placed > 2 &&
               greedy.get_placed_sites().get_sites().size() == static_cast<std::size_t>(placed) &&
               apart,
           "a planner places nothing where something was placed after it searched");

    // The player leaves during the search.
    Stood leaving(land, opened->level.start);
    game::Planner left(leaving, script(R"(
        world:place("site", world:find({ "hall" }, player.at, 400, 550)[1])
    )"),
                       check::get_dungeons());
    left.run_tick();
    left.remove_player(1);
    expect(leaving.get_placed_sites().get_sites().empty(),
           "a planner's turn does nothing when its player leaves");
}

namespace {

// Every site is saved, and listed under the columns that it covers.
void check_saved_sites(game::OpenedWorld again, const Placements& sites) {
    places::PlacedSites& places = *again.state.places;
    std::set<std::string> listed;
    again.state.store->scan("column_site/", [&](std::string_view key, std::string_view) {
        listed.insert(std::string(key.substr(key.rfind('/') + 1)));
        return true;
    });
    const bool are_same = std::ranges::all_of(sites, [&](const auto& each) {
        const places::KnownSite* site = places.find_or_load(each.first);
        return site != nullptr && site->placement == each.second &&
               listed.contains(std::format("{:010}", each.first));
    });
    expect(are_same && listed.size() == sites.size(), "the sites of a world are saved");
}

// Progress comes from the object that stands for a site, which sees a player go
// in and come out. Returns the sites.
Placements check_player_progress(const std::shared_ptr<const land::MapLand>& map,
                                 const game::WorldSetup& setup) {
    std::optional<game::OpenedWorld> opened = game::open_world(*map, setup);
    if (!opened) {
        expect(false, "a world is created, for a player to finish sites in");
        return {};
    }
    make_admin(*opened->state.store, "ann");
    const world::Land land = opened->level.land.value_or(world::Land());
    session::Server host(game::create_host(std::move(opened->level), std::move(opened->state), map,
                                           check::get_scripts(), false));
    Follower follower(host);
    Placements sites;
    const auto told = [&](const Heard& now) { sites.insert_range(now.told_sites); };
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
    if (sites.size() != 2) {
        expect(false, "a player joins a world with two sites near");
        return sites;
    }
    const Placements at_first = sites;
    const places::Site first = make_site(land, sites.begin()->second);
    const places::Site second = make_site(land, sites.rbegin()->second);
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
    const bool was_early = std::ranges::any_of(follower.announced_at, [&](const auto& each) {
        return !at_first.contains(each.first) && follower.ticks - each.second >= 55;
    });
    expect(was_early, "a client is told of a new site a second before it is there");
    put(way_out(second));
    expect(done() == 1 && follower.is_in_step(host),
           "leaving through the way out finishes the site, in any order");
    return sites;
}

} // namespace

void check_sites(const std::shared_ptr<const land::MapLand>& map,
                 const std::filesystem::path& keep) {
    const game::WorldSetup setup = {
        .start = std::nullopt,
        .save_folder = keep,
        .block = 4,
        .levels = 11,
    };
    const Placements sites = check_player_progress(map, setup);
    if (std::optional<game::OpenedWorld> again = game::open_world(*map, setup)) {
        check_saved_sites(std::move(*again), sites);
    } else {
        expect(false, "the world is opened again after a player finished a site");
    }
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
    const world::Land land = opened->level.land.value_or(world::Land());
    session::Server host(game::create_host(std::move(opened->level), std::move(opened->state), map,
                                           check::get_scripts(), false));
    Follower follower(host);
    Placements shown;
    std::map<places::SiteId, bool> whole;
    // Counts the times that each site was sent.
    std::map<places::SiteId, int> times_told;
    const auto told = [&](const Heard& now) {
        for (const auto& [id, placement] : now.told_sites) {
            shown[id] = placement;
            whole[id] = now.whole.at(id);
        }
        for (const places::SiteId id : now.gone) {
            shown.erase(id);
            whole.erase(id);
        }
        for (const places::SiteId id : now.sites) {
            times_told[id] += 1;
        }
        return now;
    };
    const Heard joined =
        told(send_request(host, game::Join{.seat = 1, .character = {}, .name = "Ann"}));
    if (joined.welcomes.size() != 1 || shown.size() != 2) {
        expect(false, "a player joins a world, and sees the two sites ahead");
        return;
    }
    const sim::CharacterId who = joined.welcomes.front().character;
    const places::SiteId first_id = shown.begin()->first;
    const world::Box first_area = shown.begin()->second.area;
    const places::Site first = make_site(land, shown.begin()->second);
    // The distance to a site, seen from above, in metres.
    const auto off = [&](const world::Box& extent) {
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
            return whole.at(each.first) == (off(each.second.area) <= 256.0);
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
    expect(shown.contains(first_id) && !whole.at(first_id) && as_near() &&
               follower.has_sites(shown),
           "a site that comes back into view is shown from outside again");
    put(world::add_offset(dungeon::get_entrance(first.envelope), {2.0F, 0.5F, 0.0F}));
    expect(shown.contains(first_id) && whole.at(first_id) && follower.is_in_step(host) &&
               follower.has_sites(shown) && follower.count_holes() >= 1,
           "a site is shown whole when the player reaches it, and is simulated too");
    // A site stays whole a little beyond the distance at which it became so.
    const int before = times_told[first_id];
    put(world::add_offset(out, {-300.0F, 0.5F, 0.0F}));
    const double little = off(first_area);
    const bool kept =
        shown.contains(first_id) && whole.at(first_id) && times_told[first_id] == before;
    put(world::add_offset(out, {-600.0F, 0.5F, 0.0F}));
    expect(little > 256.0 && little < 384.0 && kept && shown.contains(first_id) &&
               !whole.at(first_id) && times_told[first_id] == before + 1 &&
               follower.is_in_step(host) && follower.has_sites(shown),
           "a whole site stays whole slightly further away than it became whole, and is then shown "
           "from outside");
}

} // namespace hostcheck
