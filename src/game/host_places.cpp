// The part of the host that looks after places: it loads and makes them near
// players, places and replaces them, and tells clients of them.

#include "game/host.h"
#include "game/object_messages.h"
#include "game/place_hash.h"
#include "logging/logging.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <map>
#include <utility>

namespace game {

namespace {

// Places are made this many columns around a character, which covers more than
// the parts it wakes.
constexpr std::int32_t kMakeColumns = 2;

// Allows for ground being gathered around a body, not only under it. In cells.
constexpr std::int32_t kPlaceMargin = (sim::kGroundChunks + 2) * world::kChunkCells;

// In cells. Places stay shown a little further out than where they appear, so
// that they do not flicker at the edge.
constexpr std::int32_t kShowWholeWithin = 256 * world::kCellsPerMetre;
constexpr std::int32_t kKeepWholeWithin = 384 * world::kCellsPerMetre;
// The outside is seen from this many times the height that its script claims, but no
// further than the second number, which is how far places are looked for.
constexpr std::int32_t kSeenFromHeights = 50;
constexpr std::int32_t kFurthestSeen = 4000 * world::kCellsPerMetre;

// The cells of a column and of `more` columns on each side.
struct Square {
    world::Cell low;
    world::Cell high;
};
const logging::Tag kLog("game.places");

Square get_square(PartId column, std::int32_t more = 0) {
    const std::int32_t across = world::kSectorCells;
    return {
        .low = world::Cell((column.x - more) * across, 0, (column.z - more) * across),
        .high = world::Cell((column.x + more + 1) * across, 0, (column.z + more + 1) * across),
    };
}

// Horizontal distance to the nearest of `from`, in cells.
double get_distance(const world::Area& extent, const std::vector<world::Cell>& from) {
    double least = std::numeric_limits<double>::infinity();
    for (const world::Cell at : from) {
        // From the middle, the short way round the world.
        const world::Vec3 apart = world::get_offset(
            world::make_position(world::make_cell(extent.low) +
                                 world::Cell(extent.size.x / 2, at.y, extent.size.z / 2)),
            world::make_position(at));
        const auto get_beyond = [](float metres, std::int32_t size) {
            const double cells = std::abs(static_cast<double>(metres)) * world::kCellsPerMetre;
            return std::max(cells - (static_cast<double>(size) / 2.0), 0.0);
        };
        const double east = get_beyond(apart.x, extent.size.x);
        const double south = get_beyond(apart.z, extent.size.z);
        least = std::min(least, std::hypot(east, south));
    }
    return least;
}

} // namespace

void Host::raise_places_version(std::optional<world::Area> area) {
    constexpr std::size_t kChangesKept = 64;
    places_version_ += 1;
    places_changes_.push_back({.version = places_version_, .area = area});
    if (places_changes_.size() > kChangesKept) {
        places_changes_.pop_front();
    }
}

bool Host::has_place_changed(std::uint64_t version, world::Cell low, world::Cell high) const {
    if (version == places_version_) {
        return false;
    }
    // A change that is no longer kept may have been anywhere.
    if (places_changes_.empty() || places_changes_.front().version > version + 1) {
        return true;
    }
    const world::Area area{.low = get_flat(low), .size = get_flat(high - low)};
    return std::ranges::any_of(places_changes_, [&](const PlacesChange& each) {
        return each.version > version && (!each.area || is_overlapping(*each.area, area));
    });
}

// Returns the places over the parts that are made, and those that a client with
// these parts may need soon.
Host::FollowerPlaces Host::find_follower_places(const std::vector<PartId>& parts) const {
    FollowerPlaces found;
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
    visit_near(kPlaceMargin, [&](const places::KnownPlace* place) {
        if (place->made) {
            found.wanted.insert(place->id);
        }
    });
    visit_near(kPlaceMargin + world::kSectorCells, [&](const places::KnownPlace* place) {
        if (!found.wanted.contains(place->id) && !has_failed(*place)) {
            found.coming.emplace(place->id, place->placement);
        }
    });
    return found;
}

// Returns the changes that give the client exactly the places over `parts`, and
// tell it early of those that may come.
std::vector<Change> Host::collect_follower_changes(session::ClientId client,
                                                   const std::vector<PartId>& parts, bool all) {
    ClientPlaces& told = client_places_[client];
    if (all) {
        told.followed.clear();
        told.announced.clear();
    } else if (told.followed_parts == parts && std::ranges::none_of(parts, [&](PartId part) {
                   const Square near = get_square(part);
                   const world::Cell margin(kPlaceMargin + world::kSectorCells, 0,
                                            kPlaceMargin + world::kSectorCells);
                   return has_place_changed(told.followed_version, near.low - margin,
                                            near.high + margin);
               })) {
        told.followed_version = places_version_;
        return {};
    }
    told.followed_version = places_version_;
    told.followed_parts = parts;
    auto [wanted, coming] = find_follower_places(parts);
    std::vector<Change> changes;
    // It may have been told of a switch since its world, or have missed one.
    if (all) {
        changes.emplace_back(make_clock_change());
        changes.emplace_back(ScriptsSwitched{.version = simulation_->get_kinds()->version});
    }
    for (const sim::ObjectId id : told.followed) {
        if (!wanted.contains(id)) {
            changes.emplace_back(PlaceRemoved{.id = id});
            told.announced.erase(id);
        }
    }
    for (const sim::ObjectId id : told.announced) {
        if (!coming.contains(id) && !wanted.contains(id)) {
            changes.emplace_back(PlaceRemoved{.id = id});
        }
    }
    for (const sim::ObjectId id : wanted) {
        if (!told.followed.contains(id)) {
            changes.emplace_back(PlaceAdded{.id = id, .placement = get_places().at(id).placement});
        }
    }
    std::set<sim::ObjectId> announced;
    for (const auto& [id, placement] : coming) {
        announced.insert(id);
        if (!told.announced.contains(id)) {
            changes.emplace_back(PlaceComing{.id = id, .placement = placement});
        }
    }
    told.followed = std::move(wanted);
    told.announced = std::move(announced);
    return changes;
}

// Makes the places over the parts that a character wakes, and a little further.
// The next ones are made in the background, so that they are ready by then.
void Host::load_places_near(const world::Position& at) {
    if (!world_) {
        return;
    }
    places::Places& places = *world_->places;
    const PartId column = get_column(world::normalize(at));
    const Square soon = get_square(column, kMakeColumns + 2);
    static_cast<void>(places.load_area(soon.low, soon.high));
    const auto is_waiting = [this](const places::KnownPlace* place) {
        return !place->made && is_placed(*place) && !has_failed(*place);
    };
    const Square near = get_square(column, kMakeColumns);
    std::vector<world::Area> changed;
    for (const places::KnownPlace* place : places.find_in_area(near.low, near.high)) {
        if (is_waiting(place)) {
            const world::Area area = place->placement.area;
            if (make_place(place->id, place->placement)) {
                changed.push_back(area);
            }
        }
    }
    for (const places::KnownPlace* place : places.find_in_area(soon.low, soon.high)) {
        if (is_waiting(place)) {
            place_maker_.start(get_scripts_version(), place->id, place->placement);
        }
    }
    if (!changed.empty()) {
        update_ground(changed);
    }
}

// Looks again only when a character is over another column, or the places have
// changed: nothing else brings a place within reach.
void Host::load_places_near_players() {
    for (const std::unique_ptr<ActivePlayer>& active : players_) {
        if (active->out_of_world) {
            continue;
        }
        const PartId column = get_character_column(active->character);
        const Square soon = get_square(column, kMakeColumns + 2);
        if (active->places_column == column &&
            !has_place_changed(active->places_version, soon.low, soon.high)) {
            active->places_version = places_version_;
            continue;
        }
        load_places_near(get_feet(*active));
        // Making a place raises the version, and this player has seen to that.
        active->places_column = column;
        active->places_version = places_version_;
    }
}

const std::map<sim::ObjectId, places::KnownPlace>& Host::get_places() const {
    static const std::map<sim::ObjectId, places::KnownPlace> kNone;
    return world_ ? world_->places->get_places() : kNone;
}

// Cuts holes in the land for the places that are made, and gives the simulation
// their ground. `changed` is the ground of the places that were made or made again.
void Host::update_ground(const std::vector<world::Area>& changed) {
    for (const world::Area& area : changed) {
        raise_places_version(area);
    }
    if (level_.land) {
        level_.land->holes.clear();
        for (const auto& [id, place] : get_places()) {
            if (place.made) {
                level_.land->holes.append_range(place.made->outside.holes);
            }
        }
    }
    if (simulation_) {
        simulation_->reload_ground(changed);
    }
}

// Waits for the dungeon if it is not ready. Returns false if it cannot be made, which only
// other scripts can change.
bool Host::make_place(sim::ObjectId id, const places::Placement& placement) {
    if (!world_) {
        return false;
    }
    const std::shared_ptr<const places::Place> made =
        place_maker_.finish(get_scripts_version(), id, placement);
    if (!made) {
        world_->places->set_failed(id, get_scripts_version());
        return false;
    }
    const places::KnownPlace* known = world_->places->find(id);
    const bool had_failed = known != nullptr && known->failed_with.has_value();
    world_->places->put(made);
    check_made_place(*made);
    if (had_failed) {
        // Its columns were filled without it.
        for (const world::Sector column : places::get_columns(placement.area)) {
            columns_->set_bare(column);
        }
    }
    return true;
}

bool Host::has_failed(const places::KnownPlace& place) const {
    return place.failed_with == get_scripts_version();
}

// The scripts or the land may have changed since the ground of a place was last made. Then
// the objects that it put there are out of date, and what is there may be in rock.
void Host::check_made_place(const places::Place& place) {
    const std::uint64_t now = make_place_hash(place);
    const std::optional<std::uint64_t> before = find_made_hash(place.id);
    if (!world_ || before == now) {
        return;
    }
    WorldState& world = *world_;
    world.made.insert_or_assign(place.id, now);
    world.unsaved_made.insert(place.id);
    if (!before) {
        return;
    }
    logging::log_info(kLog, "the place {} is not what it was, so its objects are replaced",
                      place.id);
    // The columns get them again, and are told which ones are out of date.
    for (const world::Sector column : places::get_columns(place.placement.area)) {
        columns_->set_bare(column);
    }
    changed_places_.push_back(place.id);
}

// Puts players at the nearest free spot who are lost where a place has changed, or where
// they have just arrived: by joining, landing, a portal, or going to a remembered position.
void Host::move_lost_players() {
    const std::vector<sim::ObjectId> changed = std::exchange(changed_places_, {});
    if (!world_ || !level_.land) {
        return;
    }
    const places::Places& places = *world_->places;
    const world::Land& land = *level_.land;
    for (const std::unique_ptr<ActivePlayer>& active : players_) {
        if (active->out_of_world) {
            continue;
        }
        const sim::CharacterView character = simulation_->get_character(active->character);
        // Flying characters go through everything, so landing counts as arriving.
        if ((character.modes & sim::kFlying) != 0) {
            active->checked_travels.reset();
            continue;
        }
        const std::uint32_t travels = simulation_->count_travels(active->character);
        const bool has_arrived = active->checked_travels != travels;
        active->checked_travels = travels;
        const world::Cell at = world::get_cell(character.feet);
        for (const places::KnownPlace* place : places.find_in_area(at, at + world::Cell(1, 0, 1))) {
            if (!place->made || (!has_arrived && !std::ranges::contains(changed, place->id))) {
                continue;
            }
            if (const auto free = places::find_free_position(*place->made, land, character.feet)) {
                move_player(*active, *free);
                break;
            }
        }
    }
}

// The ground of the new object appears after a second, so that everyone has made
// its dungeon by then and nobody has to wait.
sim::ObjectId Host::add_place(const places::Placement& placement, const dungeon::Outside& outside) {
    if (!world_ || !level_.land || !simulation_->get_kinds()->by_name.contains(placement.kind)) {
        return {};
    }
    WorldState& world = *world_;
    const sim::ObjectId id = simulation_->take_object_id();
    const sim::Object object =
        make_place_object(id, placement, places::get_origin(*level_.land, placement.area), outside);
    const PartId column = get_column(object.position);
    report_change(ContentsAdded{.column = column, .values = {}, .objects = {object}},
                  std::vector{column});
    simulation_->load_column({.column = column, .values = {}, .objects = {object}});
    world.places->add(id, placement);
    world.unsaved_places.insert(id);
    // They get the objects inside once the place is there.
    for (const world::Sector each : places::get_columns(placement.area)) {
        columns_->set_bare(each);
    }
    coming_places_.emplace(id, simulation_->get_world_time() + kSecondsOfNotice);
    place_maker_.start(get_scripts_version(), id, placement);
    raise_places_version(placement.area);
    return id;
}

// False while its dungeon is still coming.
bool Host::is_placed(const places::KnownPlace& place) const {
    return !coming_places_.contains(place.id);
}

void Host::finish_coming_places() {
    std::vector<sim::ObjectId> due;
    for (const auto& [id, due_time] : coming_places_) {
        if (due_time <= simulation_->get_world_time()) {
            due.push_back(id);
        }
    }
    std::ranges::for_each(due, [this](sim::ObjectId id) { finish_place(id); });
}

// Returns false if a place there is still coming or not made yet.
bool Host::fill_column(world::Sector column) {
    if (!world_ || !level_.land) {
        return false;
    }
    places::Places& places = *world_->places;
    const world::Land& land = *level_.land;
    const Square cells = get_square(column);
    static_cast<void>(places.load_area(cells.low, cells.high));
    std::vector<const places::KnownPlace*> over = places.find_in_area(cells.low, cells.high);
    std::erase_if(over, [this](const places::KnownPlace* place) { return has_failed(*place); });
    if (!std::ranges::all_of(over, [this](const places::KnownPlace* place) {
            return is_placed(*place) && place->made;
        })) {
        return false;
    }
    const std::vector<sim::ObjectInfo> lying =
        over.empty() ? std::vector<sim::ObjectInfo>()
                     : simulation_->get_objects().collect_infos_over(column);
    std::vector<PartitionMessage> messages;
    for (const places::KnownPlace* place : over) {
        const std::uint64_t hash = find_made_hash(place->id).value_or(0);
        messages.push_back(make_place_made_message(*place->made, hash, cells.low));
        // Whatever lies there and is lost is put at a free spot.
        for (const sim::ObjectInfo& object : lying) {
            if (sim::is_character(object.id)) {
                continue;
            }
            if (const auto free = places::find_free_position(*place->made, land, object.position)) {
                messages.push_back(make_put_message(object, *free));
            }
        }
        for (PartitionMessage& each : make_place_messages(*place->made, hash)) {
            if (get_column(world::normalize(each.at)) == column) {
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
    // Copied, because filling one takes it out.
    const std::set<world::Sector> waiting = columns_->get_waiting();
    for (const world::Sector column : waiting) {
        if (fill_column(column)) {
            columns_->set_filled(column);
        }
    }
}

// The objects inside come from fill_bare_columns.
void Host::finish_place(sim::ObjectId id) {
    if (!world_) {
        return;
    }
    coming_places_.erase(id);
    const world::Area area = world_->places->find(id)->placement.area;
    if (make_place(id, world_->places->find(id)->placement)) {
        update_ground({area});
    }
}

void Host::send_places() {
    if (!world_) {
        return;
    }
    // Movements shorter than this are ignored.
    constexpr std::int32_t kMoved = 8 * world::kCellsPerMetre;
    places::Places& places = *world_->places;
    const auto has_barely_moved = [](world::Cell was, world::Cell now) {
        return std::abs(was.x - now.x) < kMoved && std::abs(was.z - now.z) < kMoved;
    };
    // Sorted once, so that the time does not grow with clients times players.
    std::map<session::ClientId, std::vector<world::Cell>> positions_of;
    for (const std::unique_ptr<ActivePlayer>& active : players_) {
        positions_of[active->client].push_back(world::get_cell(get_feet(*active)));
    }
    for (auto& [client, told] : client_places_) {
        std::vector<world::Cell> positions = std::move(positions_of[client]);
        const world::Cell reach(kFurthestSeen, 0, kFurthestSeen);
        const bool are_places_changed = std::ranges::any_of(positions, [&](world::Cell at) {
            return has_place_changed(told.shown_version, at - reach,
                                     at + reach + world::Cell(1, 0, 1));
        });
        if (!are_places_changed &&
            std::ranges::equal(told.positions, positions, has_barely_moved)) {
            told.shown_version = places_version_;
            continue;
        }
        // Load the places within reach first.
        for (const world::Cell at : positions) {
            static_cast<void>(places.load_area(at - reach, at + reach + world::Cell(1, 0, 1)));
        }
        told.shown_version = places_version_;
        told.positions = std::move(positions);
        send_places_to(client, told);
    }
}

// In cells. The script is only asked once for each plan, until the scripts change.
std::int32_t Host::get_seen_distance(const places::Placement& placement) {
    const auto [found, is_new] =
        seen_distances_.try_emplace(std::pair(placement.kind, placement.plan), 0);
    if (is_new) {
        const dungeon::Claim claim =
            dungeons_->get_claim(placement.kind, placement.plan).value_or(dungeon::Claim());
        found->second = std::min(claim.height * kSeenFromHeights, kFurthestSeen);
    }
    return found->second;
}

void Host::send_places_to(session::ClientId client, ClientPlaces& told) {
    if (!world_) {
        return;
    }
    const places::Places& places = *world_->places;
    // Remove the ones that are gone or too far away.
    std::erase_if(told.shown, [&](const auto& shown) {
        const places::KnownPlace* place = places.find(shown.first);
        // Kept a tenth further out than where it appears.
        if (place != nullptr && !has_failed(*place) &&
            get_distance(place->placement.area, told.positions) * 10.0 <=
                get_seen_distance(place->placement) * 11.0) {
            return false;
        }
        server_->send(client, PlaceHidden{.id = shown.first});
        return true;
    });
    std::map<sim::ObjectId, const places::KnownPlace*> nearby;
    const world::Cell reach(kFurthestSeen, 0, kFurthestSeen);
    for (const world::Cell at : told.positions) {
        for (const places::KnownPlace* place :
             places.find_in_area(at - reach, at + reach + world::Cell(1, 0, 1))) {
            if (is_placed(*place) && !has_failed(*place)) {
                nearby.emplace(place->id, place);
            }
        }
    }
    for (const auto& [id, found] : nearby) {
        const double distance = get_distance(found->placement.area, told.positions);
        const auto old = told.shown.find(id);
        const bool was_shown = old != told.shown.end();
        const bool is_whole = distance <= kShowWholeWithin ||
                              (was_shown && old->second && distance <= kKeepWholeWithin);
        if (was_shown ? old->second == is_whole : distance > get_seen_distance(found->placement)) {
            continue;
        }
        server_->send(client, PlaceShown{
                                  .id = id,
                                  .placement = found->placement,
                                  .is_complete = is_whole,
                              });
        told.shown.insert_or_assign(id, is_whole);
    }
}

} // namespace game
