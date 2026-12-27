// The part of the host that looks after sites: it loads and makes them near
// players, places and replaces them, and tells clients of them.

#include "game/host.h"
#include "game/object_messages.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <map>
#include <utility>

namespace game {

namespace {

// Sites are made this many columns around a character, which covers more than
// the parts it wakes.
constexpr std::int32_t kMakeColumns = 2;

// Allows for ground being gathered around a body, not only under it. In cells.
constexpr std::int32_t kSiteMargin = (sim::kGroundChunks + 2) * world::kChunkCells;

// In cells. Sites stay shown a little further out than where they appear, so
// that they do not flicker at the edge.
constexpr std::int32_t kShowWholeWithin = 256 * world::kCellsPerMetre;
constexpr std::int32_t kKeepWholeWithin = 384 * world::kCellsPerMetre;
constexpr std::int32_t kShowWithin = 2000 * world::kCellsPerMetre;
constexpr std::int32_t kKeepShownWithin = 2200 * world::kCellsPerMetre;

// The cells of a column and of `more` columns on each side.
struct Square {
    world::Cell low;
    world::Cell high;
};
Square get_square(PartId column, std::int32_t more = 0) {
    const std::int32_t across = world::kSectorCells;
    return {
        .low = world::Cell((column.x - more) * across, 0, (column.z - more) * across),
        .high = world::Cell((column.x + more + 1) * across, 0, (column.z + more + 1) * across),
    };
}

// Horizontal distance to the nearest of `from`, in cells.
double get_distance(const world::Box& extent, const std::vector<world::Cell>& from) {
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

} // namespace

// Returns the sites over the parts that are made, and those that a client with
// these parts may need soon.
Host::FollowerSites Host::find_follower_sites(const std::vector<PartId>& parts) const {
    FollowerSites found;
    if (!world_) {
        return found;
    }
    const auto visit_near = [&](std::int32_t cells, const auto& visit) {
        const world::Cell margin(cells, 0, cells);
        for (const PartId part : parts) {
            const Square near = get_square(part);
            std::ranges::for_each(
                world_->places->find_in_area(near.low - margin, near.high + margin), visit);
        }
    };
    visit_near(kSiteMargin, [&](const places::KnownSite* site) {
        if (site->made) {
            found.wanted.insert(site->number);
        }
    });
    visit_near(kSiteMargin + world::kSectorCells, [&](const places::KnownSite* site) {
        if (!found.wanted.contains(site->number)) {
            found.coming.emplace(site->number, site->placement);
        }
    });
    return found;
}

// Returns the changes that give the client exactly the sites over `parts`, and
// tell it early of those that may come.
std::vector<Change> Host::collect_follower_changes(session::ClientId client,
                                                   const std::vector<PartId>& parts, bool all) {
    ClientSites& sites = client_sites_[client];
    if (all) {
        sites.followed.clear();
        sites.announced.clear();
    } else if (sites.followed_version == sites_version_ && sites.followed_parts == parts) {
        return {};
    }
    sites.followed_version = sites_version_;
    sites.followed_parts = parts;
    auto [wanted, coming] = find_follower_sites(parts);
    std::vector<Change> changes;
    // It may have been told of a switch since its world, or have missed one.
    if (all) {
        changes.emplace_back(make_clock_change());
        changes.emplace_back(ScriptsSwitched{.version = simulation_->get_kinds()->version});
    }
    for (const std::uint32_t number : sites.followed) {
        if (!wanted.contains(number)) {
            changes.emplace_back(SiteRemoved{.number = number});
            sites.announced.erase(number);
        }
    }
    for (const std::uint32_t number : sites.announced) {
        if (!coming.contains(number) && !wanted.contains(number)) {
            changes.emplace_back(SiteRemoved{.number = number});
        }
    }
    for (const std::uint32_t number : wanted) {
        if (!sites.followed.contains(number)) {
            changes.emplace_back(
                SiteAdded{.number = number, .placement = get_sites().at(number).placement});
        }
    }
    std::set<std::uint32_t> announced;
    for (const auto& [number, placement] : coming) {
        announced.insert(number);
        if (!sites.announced.contains(number)) {
            changes.emplace_back(SiteComing{.number = number, .placement = placement});
        }
    }
    sites.followed = std::move(wanted);
    sites.announced = std::move(announced);
    return changes;
}

// Makes the sites over the parts that a character wakes, and a little further.
// The next ones are made in the background, so that they are ready by then.
void Host::load_sites_near(const world::Position& at) {
    if (!world_) {
        return;
    }
    places::PlacedSites& places = *world_->places;
    const Square soon = get_square(get_column(at), kMakeColumns + 2);
    static_cast<void>(places.load_area(soon.low, soon.high));
    const auto is_waiting = [this](const places::KnownSite* site) {
        return !site->made && is_placed(*site);
    };
    const Square near = get_square(get_column(at), kMakeColumns);
    bool changed = false;
    for (const places::KnownSite* site : places.find_in_area(near.low, near.high)) {
        if (is_waiting(site)) {
            changed = make_site(site->number, site->placement) || changed;
        }
    }
    for (const places::KnownSite* site : places.find_in_area(soon.low, soon.high)) {
        if (is_waiting(site)) {
            site_maker_.start(site->number, site->placement);
        }
    }
    if (changed) {
        update_ground();
    }
}

void Host::load_sites_near_players() {
    for (const std::unique_ptr<ActivePlayer>& active : players_) {
        if (!active->out_of_world) {
            load_sites_near(get_feet(*active));
        }
    }
}

const std::map<std::uint32_t, places::KnownSite>& Host::get_sites() const {
    static const std::map<std::uint32_t, places::KnownSite> kNone;
    return world_ ? world_->places->get_sites() : kNone;
}

// Cuts holes in the land for the sites that are made, and gives the simulation
// their ground.
void Host::update_ground() {
    sites_version_ += 1;
    if (level_.land) {
        level_.land->holes.clear();
        for (const auto& [number, site] : get_sites()) {
            if (site.made) {
                level_.land->holes.push_back(site.made->hole);
            }
        }
    }
    if (simulation_) {
        simulation_->reload_ground();
    }
}

// Waits for the dungeon if it is not ready. If it cannot be made, removes the site
// and returns false.
bool Host::make_site(std::uint32_t number, const places::Placement& placement) {
    if (!world_) {
        return false;
    }
    const std::shared_ptr<const places::PlacedSite> made = site_maker_.finish(number, placement);
    if (made) {
        world_->places->put(made);
        return true;
    }
    world_->places->remove_invalid(number);
    return false;
}

// The site appears after a second of ticks, so that everyone has made its
// dungeon by then and nobody has to wait.
void Host::add_coming_site(std::uint32_t number, const places::Placement& placement) {
    coming_sites_.emplace(number,
                          simulation_->get_tick() + simulation_->get_tick_rate().get_per_second());
    site_maker_.start(number, placement);
    sites_version_ += 1;
}

// False while its dungeon is still coming.
bool Host::is_placed(const places::KnownSite& site) const {
    return !coming_sites_.contains(site.number);
}

void Host::finish_coming_sites() {
    std::vector<std::uint32_t> due;
    for (const auto& [number, due_tick] : coming_sites_) {
        if (due_tick <= simulation_->get_tick()) {
            due.push_back(number);
        }
    }
    std::ranges::for_each(due, [this](std::uint32_t number) { finish_site(number); });
    if (!due.empty()) {
        save();
    }
}

namespace {

std::vector<PartitionMessage> collect_messages(const world::Level& level,
                                               const places::PlacedSite& site) {
    std::vector<PartitionMessage> messages = make_site_messages(site);
    if (level.land) {
        messages.push_back(make_entrance_message(*level.land, site));
    }
    return messages;
}

} // namespace

// Returns false if the dungeon of a site there is not made yet.
bool Host::fill_column(world::Sector column) {
    if (!world_) {
        return false;
    }
    places::PlacedSites& places = *world_->places;
    const Square cells = get_square(column);
    static_cast<void>(places.load_area(cells.low, cells.high));
    std::vector<PartitionMessage> messages;
    for (const places::KnownSite* site : places.find_in_area(cells.low, cells.high)) {
        // One that is still coming brings its objects itself.
        if (!is_placed(*site)) {
            continue;
        }
        if (!site->made) {
            return false;
        }
        for (PartitionMessage& each : collect_messages(level_, *site->made)) {
            if (get_column(each.at) == column) {
                messages.push_back(std::move(each));
            }
        }
    }
    send_all_to_partitions(std::move(messages));
    return true;
}

void Host::fill_bare_columns() {
    if (!world_) {
        return;
    }
    columns_->forget_next(simulation_->get_world_time());
    for (const std::unique_ptr<ActivePlayer>& active : players_) {
        if (active->out_of_world) {
            continue;
        }
        const world::Sector middle = get_column(get_feet(*active));
        for (std::int32_t south = -1; south <= 1; ++south) {
            for (std::int32_t east = -1; east <= 1; ++east) {
                const world::Sector column(middle.x + east, 0, middle.z + south);
                if (columns_->is_bare(column) && fill_column(column)) {
                    columns_->set_filled(column);
                }
            }
        }
    }
}

// The site's objects appear at once. Later, fill_bare_columns makes them again.
void Host::finish_site(std::uint32_t number) {
    if (!world_) {
        return;
    }
    WorldState& world = *world_;
    coming_sites_.erase(number);
    const places::Placement placement = world.places->find(number)->placement;
    if (!make_site(number, placement)) {
        return;
    }
    const places::PlacedSite& site = *world.places->find(number)->made;
    world.unsaved_sites.insert(number);
    world.new_sites.insert(number);
    send_all_to_partitions(collect_messages(level_, site));
    update_ground();
}

void Host::send_sites() {
    if (!world_) {
        return;
    }
    // Movements shorter than this are ignored.
    constexpr std::int32_t kMoved = 8 * world::kCellsPerMetre;
    places::PlacedSites& places = *world_->places;
    const auto has_barely_moved = [](world::Cell was, world::Cell now) {
        return std::abs(was.x - now.x) < kMoved && std::abs(was.z - now.z) < kMoved;
    };
    for (auto& [client, sites] : client_sites_) {
        std::vector<world::Cell> positions;
        for (const std::unique_ptr<ActivePlayer>& active : players_) {
            if (active->client == client) {
                positions.push_back(world::get_cell(get_feet(*active)));
            }
        }
        if (sites.shown_version == sites_version_ &&
            std::ranges::equal(sites.positions, positions, has_barely_moved)) {
            continue;
        }
        // Load the sites within reach first.
        const world::Cell reach(kKeepShownWithin, 0, kKeepShownWithin);
        for (const world::Cell at : positions) {
            static_cast<void>(places.load_area(at - reach, at + reach + world::Cell(1, 0, 1)));
        }
        sites.shown_version = sites_version_;
        sites.positions = std::move(positions);
        send_sites_to(client, sites);
    }
}

void Host::send_sites_to(session::ClientId client, ClientSites& sites) {
    if (!world_) {
        return;
    }
    const places::PlacedSites& places = *world_->places;
    // Remove the ones that are gone or too far away.
    std::erase_if(sites.shown, [&](const auto& shown) {
        const places::KnownSite* site = places.find(shown.first);
        if (site != nullptr && get_distance(site->area, sites.positions) <= kKeepShownWithin) {
            return false;
        }
        server_->send(client, SiteHidden{.number = shown.first});
        return true;
    });
    std::map<std::uint32_t, const places::KnownSite*> nearby;
    const world::Cell reach(kKeepShownWithin, 0, kKeepShownWithin);
    for (const world::Cell at : sites.positions) {
        for (const places::KnownSite* site :
             places.find_in_area(at - reach, at + reach + world::Cell(1, 0, 1))) {
            if (is_placed(*site)) {
                nearby.emplace(site->number, site);
            }
        }
    }
    for (const auto& [number, found] : nearby) {
        const double distance = get_distance(found->area, sites.positions);
        const auto old = sites.shown.find(number);
        const bool was_shown = old != sites.shown.end();
        const bool is_whole = distance <= kShowWholeWithin ||
                              (was_shown && old->second && distance <= kKeepWholeWithin);
        if (was_shown ? old->second == is_whole : distance > kShowWithin) {
            continue;
        }
        server_->send(client, SiteShown{
                                  .number = number,
                                  .placement = found->placement,
                                  .is_complete = is_whole,
                              });
        sites.shown.insert_or_assign(number, is_whole);
    }
}

} // namespace game
