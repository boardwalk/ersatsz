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
            found.wanted.emplace(site->number, get_stamp(site->number));
        }
    });
    visit_near(kSiteMargin + world::kSectorCells, [&](const places::KnownSite* site) {
        const auto soon = coming_sites_.find(site->number);
        if (soon != coming_sites_.end()) {
            found.coming.emplace(site->number, soon->second.placement);
        } else if (!found.wanted.contains(site->number)) {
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
    } else if (sites.followed_stamp == last_stamp_ && sites.followed_parts == parts) {
        return {};
    }
    sites.followed_stamp = last_stamp_;
    sites.followed_parts = parts;
    auto [wanted, coming] = find_follower_sites(parts);
    std::vector<Change> changes;
    for (const auto& [number, stamp] : sites.followed) {
        if (!wanted.contains(number)) {
            changes.emplace_back(SiteRemoved{.number = number});
            sites.announced.erase(number);
        }
    }
    for (const auto& [number, seed] : sites.announced) {
        if (!coming.contains(number) && !wanted.contains(number)) {
            changes.emplace_back(SiteRemoved{.number = number});
        }
    }
    for (const auto& [number, stamp] : wanted) {
        const auto old = sites.followed.find(number);
        if (old == sites.followed.end() || old->second != stamp) {
            changes.emplace_back(
                SiteAdded{.number = number, .placement = get_sites().at(number).placement});
        }
    }
    std::map<std::uint32_t, std::uint64_t> announced;
    for (const auto& [number, placement] : coming) {
        announced.emplace(number, placement.seed);
        const auto old = sites.announced.find(number);
        if (old == sites.announced.end() || old->second != placement.seed) {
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

std::uint64_t Host::get_stamp(std::uint32_t number) const {
    const auto stamp = site_stamps_.find(number);
    return stamp != site_stamps_.end() ? stamp->second : 0;
}

// Cuts holes in the land for the sites that are made, and gives the simulation
// their ground.
void Host::update_ground() {
    last_stamp_ += 1;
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

// Waits for the dungeon if it is not ready. Returns false if it cannot be made,
// which leaves the site as it was, or removes it if it was never made.
bool Host::make_site(std::uint32_t number, const places::Placement& placement) {
    if (!world_) {
        return false;
    }
    const std::shared_ptr<const places::PlacedSite> made = site_maker_.finish(number, placement);
    if (made) {
        world_->places->put(made);
        return true;
    }
    if (const places::KnownSite* site = world_->places->find(number);
        site != nullptr && site->placement == placement) {
        world_->places->remove_invalid(number);
    }
    return false;
}

// The site appears after a fixed number of ticks, so that everyone has made its
// dungeon by then and nobody has to wait.
void Host::add_coming_site(std::uint32_t number, const places::Placement& placement, bool is_new) {
    constexpr std::uint64_t kTicksAhead = kTicksPerSecond;
    coming_sites_.insert_or_assign(number, ComingSite{
                                               .placement = placement,
                                               .due_tick = simulation_->get_tick() + kTicksAhead,
                                               .is_new = is_new,
                                           });
    site_maker_.start(number, placement);
    last_stamp_ += 1;
}

// False while its first dungeon is still coming.
bool Host::is_placed(const places::KnownSite& site) const {
    const auto coming = coming_sites_.find(site.number);
    return coming == coming_sites_.end() || !coming->second.is_new;
}

void Host::finish_coming_sites() {
    std::vector<std::uint32_t> due;
    for (const auto& [number, coming] : coming_sites_) {
        if (coming.due_tick <= simulation_->get_tick()) {
            due.push_back(number);
        }
    }
    std::ranges::for_each(due, [this](std::uint32_t number) { finish_site(number); });
    if (!due.empty()) {
        save();
    }
}

namespace {

std::vector<PartitionMessage> collect_objects(const world::Level& level,
                                              const places::PlacedSite& site) {
    std::vector<PartitionMessage> messages = make_object_messages(site);
    // Only the first site has one, because one at every site would be too many.
    if (site.number == 1 && level.land) {
        messages.push_back(make_bind_point_message(*level.land, site));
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
        for (PartitionMessage& each : collect_objects(level_, *site->made)) {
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
    columns_->forget_next(simulation_->get_tick());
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
    const ComingSite coming = coming_sites_.at(number);
    coming_sites_.erase(number);
    if (!make_site(number, coming.placement)) {
        return;
    }
    if (!coming.is_new) {
        clear_site(*world.places->find(number));
    }
    const places::PlacedSite& site = *world.places->find(number)->made;
    world.unsaved_sites.try_emplace(number);
    world.changed_sites.try_emplace(number);
    send_all_to_partitions(collect_objects(level_, site));
    update_ground();
    site_stamps_.insert_or_assign(number, last_stamp_);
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
        if (sites.shown_stamp == last_stamp_ &&
            std::ranges::equal(sites.positions, positions, has_barely_moved)) {
            continue;
        }
        // Load the sites within reach first.
        const world::Cell reach(kKeepShownWithin, 0, kKeepShownWithin);
        for (const world::Cell at : positions) {
            static_cast<void>(places.load_area(at - reach, at + reach + world::Cell(1, 0, 1)));
        }
        sites.shown_stamp = last_stamp_;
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
        const ShownSite current{
            .stamp = get_stamp(number),
            .whole = distance <= kShowWholeWithin ||
                     (was_shown && old->second.whole && distance <= kKeepWholeWithin),
        };
        if (was_shown ? old->second == current : distance > kShowWithin) {
            continue;
        }
        server_->send(client, SiteShown{
                                  .number = number,
                                  .placement = found->placement,
                                  .is_complete = current.whole,
                              });
        sites.shown.insert_or_assign(number, current);
    }
}

// Removes the site's objects that nobody holds.
void Host::clear_site(const places::KnownSite& site) {
    if (!world_) {
        return;
    }
    WorldState& world = *world_;
    const std::vector<world::Sector> columns = places::get_site_columns(site.placement.site);
    world.unsaved_sites.insert_or_assign(site.number, columns);
    world.changed_sites.insert_or_assign(site.number, columns);
    send_all_to_partitions(make_removal_messages(site));
}

void Host::replace_site(std::uint32_t number, std::uint64_t seed) {
    if (!world_ || coming_sites_.contains(number)) {
        return;
    }
    const places::KnownSite* site = world_->places->find_or_load(number);
    if (site == nullptr || site->placement.seed == seed) {
        return;
    }
    add_coming_site(number, {.site = site->placement.site, .seed = seed, .attempt = 0}, false);
}

void Host::remove_site(std::uint32_t number) {
    if (!world_) {
        return;
    }
    places::PlacedSites& places = *world_->places;
    const places::KnownSite* site = places.find_or_load(number);
    if (site == nullptr) {
        return;
    }
    coming_sites_.erase(number);
    site_maker_.cancel(number);
    clear_site(*site);
    static_cast<void>(places.remove(number));
    site_stamps_.erase(number);
    update_ground();
    save();
}

} // namespace game
