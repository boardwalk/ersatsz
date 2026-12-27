#include "walk.h"

#include "game/object_messages.h"
#include "scripts.h"
#include "sim/input.h"
#include "sim/scripts.h"
#include "sim/sim.h"
#include "world/position.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace measure {

namespace {

// The usual rate, which every simulation here has.
constexpr auto kTickSeconds = static_cast<float>(timing::TickRate().get_seconds());
constexpr sim::CharacterId kWho = 1;

// In metres.
constexpr float kArrive = 0.2F;
constexpr float kArriveOnLedge = 0.1F;
constexpr float kArriveHeight = 0.6F;
constexpr float kSlowDown = 0.6F;

// Gives up on a move after this long.
constexpr std::uint32_t kPatience = 3 * timing::TickRate::kDefault;
constexpr std::uint32_t kTakingTicks = 16;
constexpr float kTicksPerMetre = 20.0F;

// The end of one or more moves of a route.
struct Stop {
    world::Position at;
    std::size_t move = 0;
    bool jumps = false;
    bool lands = false;
    // It has to stop here, because the next move starts at this spot exactly.
    bool is_careful = false;
    // A key or a chest to take here.
    std::optional<world::Position> gift;
};

// Doors that were opened from behind also change the marks, but are no gifts.
std::optional<world::Position> find_gift(const Map& map, unsigned marks) {
    const auto found =
        std::ranges::find_if(map.gifts, [&](const Gift& gift) { return (gift.mark & marks) != 0; });
    if (found == map.gifts.end()) {
        return std::nullopt;
    }
    return world::add_offset(world::make_position(map.base), found->place * world::kCellSize);
}

std::vector<Stop> choose_stops(const Map& map, const Route& route) {
    const auto is_leap = [&](std::size_t step) {
        return route.moves.at(step).window > 0.0F || route.moves.at(step).is_fall;
    };
    const auto get_step = [&](std::size_t step) {
        const Spot& from = map.spots.at(route.spots.at(step));
        const Spot& to = map.spots.at(route.spots.at(step + 1));
        return world::Cell(to.x - from.x, 0, to.z - from.z);
    };
    std::vector<Stop> stops;
    for (std::size_t step = 0; step < route.moves.size(); ++step) {
        const bool is_last = step + 1 == route.moves.size();
        const bool leaps_next = !is_last && is_leap(step + 1);
        const bool is_taking = route.marks.at(step + 1) != route.marks.at(step);
        if (is_last || leaps_next || is_leap(step) || is_taking ||
            get_step(step) != get_step(step + 1)) {
            stops.push_back({
                .at = map.get_position(route.spots.at(step + 1)),
                .move = step,
                .jumps = route.moves.at(step).window > 0.0F,
                .lands = is_leap(step),
                .is_careful = leaps_next || is_taking || is_leap(step),
                .gift = find_gift(map, route.marks.at(step + 1) & ~route.marks.at(step)),
            });
        }
    }
    // Through the portal, from either side.
    const world::Position exit = map.get_position(route.spots.back());
    for (const float way : {1.0F, -1.0F}) {
        stops.push_back({
            .at = world::add_offset(exit, map.exit_facing * way),
            .move = route.moves.size() - 1,
            .gift = {},
        });
    }
    return stops;
}

sim::Input choose_input(const sim::Simulation& simulation, const Stop& stop, std::uint64_t tick,
                        world::Vec3 to) {
    const float distance = std::sqrt((to.x * to.x) + (to.z * to.z));
    const float speed = stop.is_careful ? std::min(distance / kSlowDown, 1.0F) : 1.0F;
    const float scale = distance > 0.01F ? speed / distance : 0.0F;
    sim::Input input = sim::make_push_input(to.x * scale, to.z * scale);
    if (stop.jumps && distance > 0.0F) {
        sim::push_control(input, sim::kJumpControl);
    }
    // Presses again every other tick, to take keys and open doors.
    if (tick % 2 == 0 && simulation.find_usable_object(kWho)) {
        sim::push_control(input, sim::kUseControl);
    }
    return input;
}

} // namespace

Walked walk_route(const world::Level& level, const Map& map, const Route& route) {
    sim::Simulation simulation(level.pieces, {}, {}, sim::load_kinds(get_scripts()));
    for (game::PartitionMessage& message : game::make_object_messages(level, true)) {
        simulation.send_to_partition(message.at, std::move(message.name),
                                     std::move(message.values));
    }
    simulation.add_character(kWho, map.get_position(map.start));
    simulation.step({});
    Walked walked;
    const std::vector<Stop> stops = choose_stops(map, route);
    std::uint64_t tick = 0;
    for (std::size_t next = 0; next < stops.size() && simulation.count_travels(kWho) == 0; ++next) {
        const Stop& stop = stops.at(next);
        walked.move = stop.move;
        // A stretch of straight walking can be long.
        // Lets go of everything, so that the next press of jump counts.
        simulation.step({});
        tick += 1;
        const world::Vec3 way = world::get_offset(simulation.get_character(kWho).feet, stop.at);
        const float length = std::abs(way.x) + std::abs(way.z);
        const std::uint64_t limit =
            tick + kPatience + static_cast<std::uint64_t>(length * kTicksPerMetre);
        bool is_there = false;
        while (!is_there && tick < limit && simulation.count_travels(kWho) == 0) {
            const sim::CharacterView view = simulation.get_character(kWho);
            const world::Vec3 to = world::get_offset(view.feet, stop.at);
            is_there = view.on_ground &&
                       std::sqrt((to.x * to.x) + (to.z * to.z)) <
                           (stop.lands ? kArriveOnLedge : kArrive) &&
                       std::abs(to.y) < kArriveHeight;
            if (!is_there) {
                simulation.step({{kWho, choose_input(simulation, stop, tick, to)}});
                tick += 1;
            }
        }
        if (!is_there && simulation.count_travels(kWho) == 0) {
            break;
        }
        for (std::uint32_t wait = 0; stop.gift && wait < kTakingTicks; ++wait) {
            const world::Vec3 to =
                world::get_offset(simulation.get_character(kWho).feet, *stop.gift);
            const Stop beside = {.at = *stop.gift, .is_careful = true, .gift = {}};
            simulation.step({{kWho, choose_input(simulation, beside, tick, to)}});
            tick += 1;
        }
    }
    walked.arrived = simulation.count_travels(kWho) > 0;
    walked.seconds = static_cast<double>(tick) * double{kTickSeconds};
    walked.feet =
        world::get_offset(world::make_position(map.base), simulation.get_character(kWho).feet) *
        static_cast<float>(world::kCellsPerMetre);
    return walked;
}

} // namespace measure
