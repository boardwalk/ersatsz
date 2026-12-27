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
            found.wanted.insert(site->id);
        }
    });
    visit_near(kSiteMargin + world::kSectorCells, [&](const places::KnownSite* site) {
        if (!found.wanted.contains(site->id)) {
            found.coming.emplace(site->id, site->placement);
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
    for (const places::SiteId id : sites.followed) {
        if (!wanted.contains(id)) {
            changes.emplace_back(SiteRemoved{.id = id});
            sites.announced.erase(id);
        }
    }
    for (const places::SiteId id : sites.announced) {
        if (!coming.contains(id) && !wanted.contains(id)) {
            changes.emplace_back(SiteRemoved{.id = id});
        }
    }
    for (const places::SiteId id : wanted) {
        if (!sites.followed.contains(id)) {
            changes.emplace_back(SiteAdded{.id = id, .placement = get_sites().at(id).placement});
        }
    }
    std::set<places::SiteId> announced;
    for (const auto& [id, placement] : coming) {
        announced.insert(id);
        if (!sites.announced.contains(id)) {
            changes.emplace_back(SiteComing{.id = id, .placement = placement});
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
            changed = make_site(site->id, site->placement) || changed;
        }
    }
    for (const places::KnownSite* site : places.find_in_area(soon.low, soon.high)) {
        if (is_waiting(site)) {
            site_maker_.start(site->id, site->placement);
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

const std::map<places::SiteId, places::KnownSite>& Host::get_sites() const {
    static const std::map<places::SiteId, places::KnownSite> kNone;
    return world_ ? world_->places->get_sites() : kNone;
}

// Cuts holes in the land for the sites that are made, and gives the simulation
// their ground.
void Host::update_ground() {
    sites_version_ += 1;
    if (level_.land) {
        level_.land->holes.clear();
        for (const auto& [id, site] : get_sites()) {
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
bool Host::make_site(places::SiteId id, const places::Placement& placement) {
    if (!world_) {
        return false;
    }
    const std::shared_ptr<const places::PlacedSite> made = site_maker_.finish(id, placement);
    if (made) {
        world_->places->put(made);
        return true;
    }
    world_->places->remove_invalid(id);
    return false;
}

// The ground of the new object appears after a second of ticks, so that everyone has made
// its dungeon by then and nobody has to wait.
places::SiteId Host::add_site(std::string kind, const places::Placement& placement,
                              const places::Site& site) {
    if (!world_) {
        return 0;
    }
    WorldState& world = *world_;
    const places::SiteId id = simulation_->take_object_id();
    const sim::Object object = make_site_object(id, std::move(kind), placement, site);
    const PartId column = get_column(object.position);
    report_change(ContentsAdded{.column = column, .values = {}, .objects = {object}},
                  std::vector{column});
    simulation_->load_column({.column = column, .values = {}, .objects = {object}});
    world.places->add(id, placement);
    world.unsaved_sites.insert(id);
    world.new_sites.insert(id);
    // They get the objects inside once the site is there.
    for (const world::Sector each : places::get_columns(placement.area)) {
        columns_->set_bare(each);
    }
    coming_sites_.emplace(id,
                          simulation_->get_tick() + simulation_->get_tick_rate().get_per_second());
    site_maker_.start(id, placement);
    sites_version_ += 1;
    return id;
}

// False while its dungeon is still coming.
bool Host::is_placed(const places::KnownSite& site) const {
    return !coming_sites_.contains(site.id);
}

void Host::finish_coming_sites() {
    std::vector<places::SiteId> due;
    for (const auto& [id, due_tick] : coming_sites_) {
        if (due_tick <= simulation_->get_tick()) {
            due.push_back(id);
        }
    }
    std::ranges::for_each(due, [this](places::SiteId id) { finish_site(id); });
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

// Returns false if a site there is still coming or not made yet.
bool Host::fill_column(world::Sector column) {
    if (!world_) {
        return false;
    }
    places::PlacedSites& places = *world_->places;
    const Square cells = get_square(column);
    static_cast<void>(places.load_area(cells.low, cells.high));
    std::vector<PartitionMessage> messages;
    for (const places::KnownSite* site : places.find_in_area(cells.low, cells.high)) {
        if (!is_placed(*site) || !site->made) {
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

// The objects inside come from fill_bare_columns.
void Host::finish_site(places::SiteId id) {
    if (!world_) {
        return;
    }
    coming_sites_.erase(id);
    if (make_site(id, world_->places->find(id)->placement)) {
        update_ground();
    }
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
        if (site != nullptr &&
            get_distance(site->placement.area, sites.positions) <= kKeepShownWithin) {
            return false;
        }
        server_->send(client, SiteHidden{.id = shown.first});
        return true;
    });
    std::map<places::SiteId, const places::KnownSite*> nearby;
    const world::Cell reach(kKeepShownWithin, 0, kKeepShownWithin);
    for (const world::Cell at : sites.positions) {
        for (const places::KnownSite* site :
             places.find_in_area(at - reach, at + reach + world::Cell(1, 0, 1))) {
            if (is_placed(*site)) {
                nearby.emplace(site->id, site);
            }
        }
    }
    for (const auto& [id, found] : nearby) {
        const double distance = get_distance(found->placement.area, sites.positions);
        const auto old = sites.shown.find(id);
        const bool was_shown = old != sites.shown.end();
        const bool is_whole = distance <= kShowWholeWithin ||
                              (was_shown && old->second && distance <= kKeepWholeWithin);
        if (was_shown ? old->second == is_whole : distance > kShowWithin) {
            continue;
        }
        server_->send(client, SiteShown{
                                  .id = id,
                                  .placement = found->placement,
                                  .is_complete = is_whole,
                              });
        sites.shown.insert_or_assign(id, is_whole);
    }
}

} // namespace game
