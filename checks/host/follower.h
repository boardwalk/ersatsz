#pragma once

#include "common/scripts.h"
#include "game/messages.h"
#include "game/seam.h"
#include "places/places.h"
#include "session/link.h"
#include "session/replica.h"
#include "session/server.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <variant>
#include <vector>

namespace hostcheck {

using Placements = std::map<sim::ObjectId, places::Placement>;

[[nodiscard]] inline dungeon::Outside make_outside(const world::Land& land,
                                                   const places::Placement& placement) {
    return places::make_outside(*check::get_dungeons(), land, placement)
        .value_or(dungeon::Outside());
}

// Returns the end of the way out of the small game's place, which its script gives.
[[nodiscard]] inline world::Position get_way_out(const world::Land& land,
                                                 const places::Placement& placement) {
    world::Vec3 exit;
    for (const auto& [name, value] : make_outside(land, placement).values) {
        if (const auto* offset = std::get_if<world::Vec3>(&value);
            name == "exit" && offset != nullptr) {
            exit = *offset;
        }
    }
    return world::normalize(
        world::add_offset(world::make_position(places::get_origin(land, placement.area)), exit));
}

// Two metres inside its hall, by the entrance that tower.luau of the small game gives.
[[nodiscard]] inline world::Position get_place_inside(const world::Land& land,
                                                      const places::Placement& placement) {
    const world::Cell entrance = make_outside(land, placement).inside.low + world::Cell(0, 40, 100);
    return world::add_offset(world::make_position(entrance), {2.0F, 0.5F, 0.0F});
}

// Asks the small game's character of a seat to go somewhere, or with "bind" to make that the
// position that it goes back to.
[[nodiscard]] inline game::AskCharacter make_move(const session::Server& host, game::Seat seat,
                                                  sim::CharacterId who, const world::Position& to,
                                                  std::string name = "go") {
    const world::Vec3 offset = world::get_offset(host.get_simulation().get_body(who).feet, to);
    return {.seat = seat, .name = std::move(name), .values = {{"offset", offset}}};
}

// The messages on the host's own link. `following` has those that a simulation
// follows, and `said` has all of them.
struct Sorted {
    std::deque<session::HostMessage> following;
    std::deque<session::HostMessage> said;
};

// Holds on to every link, so that a later link cannot get the address of an
// earlier one.
inline Sorted& sort_messages(const std::shared_ptr<session::Link>& link) {
    static std::map<std::shared_ptr<session::Link>, Sorted> all;
    Sorted& piles = all[link];
    for (; !link->to_client.empty(); link->to_client.pop_front()) {
        session::HostMessage& each = link->to_client.front();
        if (std::holds_alternative<game::WorldInfo>(each) ||
            std::holds_alternative<game::ScriptsComing>(each) ||
            std::holds_alternative<session::FollowStarted>(each) ||
            std::holds_alternative<session::SharedUpdate>(each)) {
            piles.following.push_back(each);
        }
        piles.said.push_back(std::move(each));
    }
    return piles;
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
            if (std::unique_ptr<game::FollowerWorld> world = game::create_follower_world(each)) {
                if (replica == nullptr) {
                    replica = std::make_unique<session::Replica>(std::move(world));
                }
            } else if (std::holds_alternative<game::PlaceShown>(each) ||
                       std::holds_alternative<game::AccountsInfo>(each)) {
            } else if (replica == nullptr) {
                good = false;
            } else if (std::holds_alternative<game::ScriptsComing>(each)) {
                replica->prepare(each);
            } else if (const auto* began = std::get_if<session::FollowStarted>(&each)) {
                good = replica->start(*began) && good;
            } else if (const session::TickUpdate* ticked = session::find_update(each)) {
                good = replica->apply_tick(*ticked) && good;
                ticks += 1;
                measure_notice(ticked->changes);
                measure_notice(ticked->start_changes);
                for (const auto& [character, input] : ticked->inputs) {
                    asked_of.insert(character);
                }
            }
        }
        // Each tick was compared by its hash. The host's current state may
        // already differ, for instance by a place it has just placed.
        return good && replica && replica->is_started() &&
               replica->get_simulation().get_tick() == host.get_simulation().get_tick();
    }

    [[nodiscard]] bool has_character(sim::CharacterId character) const {
        return replica != nullptr && replica->get_simulation().has_body(character);
    }

    void measure_notice(const std::vector<game::Change>& changes) {
        for (const game::Change& change : changes) {
            if (const auto* coming = std::get_if<game::PlaceComing>(&change)) {
                announced_at[coming->id] = ticks;
            }
        }
    }

    // The land has one hole for each place.
    [[nodiscard]] std::size_t count_holes() const {
        if (replica == nullptr || !replica->get_world().get_level().land) {
            return 0;
        }
        return replica->get_world().get_level().land->holes.size();
    }

    // True if it has exactly those of `places` that are over the parts it holds.
    [[nodiscard]] bool has_places(const Placements& places) const {
        if (replica == nullptr || !replica->get_world().get_level().land) {
            return false;
        }
        constexpr std::int32_t kRound = (sim::kGroundChunks + 2) * world::kChunkCells;
        const auto column = [](std::int32_t cell) {
            return world::divide_down(cell, world::kSectorCells);
        };
        std::vector<world::Area> over;
        for (const auto& [id, placement] : places) {
            const world::Area& extent = placement.area;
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
                over.append_range(
                    make_outside(*replica->get_world().get_level().land, placement).holes);
            }
        }
        return replica->get_world().get_level().land->holes == over;
    }

    std::shared_ptr<session::Link> link;
    bool apart;
    std::unique_ptr<session::Replica> replica;
    bool good = true;
    int ticks = 0;
    // The tick at which it was told of each place that may come.
    std::map<sim::ObjectId, int> announced_at;
    // The characters it was told the input of.
    std::set<sim::CharacterId> asked_of;
};

} // namespace hostcheck
