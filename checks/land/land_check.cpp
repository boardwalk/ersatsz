#include "land_check.h"

#include "game/host.h"
#include "land/land.h"
#include "land/map.h"
#include "physics/runtime.h"
#include "places/places.h"
#include "places/site.h"
#include "render/scene.h"
#include "sim/sim.h"
#include "view/level_view.h"
#include "world/position.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <future>
#include <map>
#include <optional>
#include <vector>

namespace landcheck {

namespace {

// Somewhere in the land: metres east of the land's centre, up from the sea,
// and south of the centre.
using Spot = std::array<double, 3>;

// An edge of a triangle, the way round that the triangle goes.
struct Edge {
    Spot from{};
    Spot to{};
};

// How many metres a cell is.
constexpr double kCell = 1.0 / world::kCellsPerMetre;
// Places are told apart to this many parts of a metre.
constexpr double kParts = 2048.0;
// Two sizes of block agree along the line between them if they are no more
// than this far apart, in metres.
constexpr double kAgree = 0.02;
// And the line is looked at this many times to the metre.
constexpr double kLooks = 16.0;

using Key = std::array<std::int64_t, 6>;

Key key(const Edge& edge) {
    Key made{};
    for (std::size_t part = 0; part < 3; ++part) {
        made.at(part) = std::llround(edge.from.at(part) * kParts);
        made.at(part + 3) = std::llround(edge.to.at(part) * kParts);
    }
    return made;
}

Key turned_round(const Key& of) {
    return {of[3], of[4], of[5], of[0], of[1], of[2]};
}

// A square of the land, by its north-west corner and how far across it is,
// in metres from the land's centre.
struct Square {
    double x = 0.0;
    double z = 0.0;
    double across = 0.0;

    // Whether an edge lies along one of the square's sides.
    [[nodiscard]] bool has_on_side(const Edge& edge) const {
        const auto both = [&](std::size_t part, double at) {
            return std::abs(edge.from.at(part) - at) < 1.0e-3 &&
                   std::abs(edge.to.at(part) - at) < 1.0e-3;
        };
        return both(0, x) || both(0, x + across) || both(2, z) || both(2, z + across);
    }
};

// A hole in a land's surface, by its sides, in metres from the land's
// centre: see world::Land::holes.
struct Hole {
    double west = 0.0;
    double east = 0.0;
    double north = 0.0;
    double south = 0.0;

    // Whether an edge lies along one of its sides.
    [[nodiscard]] bool has_on_side(const Edge& edge) const {
        const auto on = [](double value, double at) { return std::abs(value - at) < 1.0e-3; };
        const auto between = [](double value, double low, double high) {
            return value > low - 1.0e-3 && value < high + 1.0e-3;
        };
        const auto along_x = [&](double at) {
            return on(edge.from[0], at) && on(edge.to[0], at) &&
                   between(edge.from[2], north, south) && between(edge.to[2], north, south);
        };
        const auto along_z = [&](double at) {
            return on(edge.from[2], at) && on(edge.to[2], at) &&
                   between(edge.from[0], west, east) && between(edge.to[0], west, east);
        };
        return along_x(west) || along_x(east) || along_z(north) || along_z(south);
    }
};

std::vector<Hole> holes_of(const world::Land& land) {
    std::vector<Hole> holes;
    holes.reserve(land.holes.size());
    for (const world::Box& box : land.holes) {
        holes.push_back({
            .west = static_cast<double>(box.low.x - land.center.x) * kCell,
            .east = static_cast<double>(box.low.x + box.size.x - land.center.x) * kCell,
            .north = static_cast<double>(box.low.z - land.center.z) * kCell,
            .south = static_cast<double>(box.low.z + box.size.z - land.center.z) * kCell,
        });
    }
    return holes;
}

Square square_of(const land::LandLevel& drawn, world::Cell round) {
    return {
        .x = static_cast<double>(drawn.x - round.x) * kCell,
        .z = static_cast<double>(drawn.z - round.z) * kCell,
        .across = static_cast<double>(drawn.block_count * drawn.block_size) * kCell,
    };
}

// The edges of one tile that have no opposite in the tile: how many of them
// are inside it, those that are along its sides, and how many are round the
// land's holes, where they are meant to have none.
struct Open {
    std::size_t inside = 0;
    std::vector<Edge> sides;
    std::size_t holed = 0;
};

Open open_edges(const render::MeshData& mesh, const Square& tile, double shift, bool far,
                const std::vector<Hole>& holes) {
    const auto spot = [&](std::uint32_t index, bool moved_far) {
        const render::Vertex& vertex = mesh.vertices[index];
        const double moved = moved_far ? shift : 0.0;
        return Spot{
            tile.x + static_cast<double>(vertex.position.x) +
                (static_cast<double>(vertex.far_east) * moved),
            static_cast<double>(moved_far ? vertex.far_height : vertex.position.y),
            tile.z + static_cast<double>(vertex.position.z) +
                (static_cast<double>(vertex.far_south) * moved),
        };
    };
    // Each edge as it is in the form looked at, and as it is near at hand,
    // which is where a hole is.
    struct Both {
        Edge edge;
        Edge near;
    };
    std::map<Key, std::vector<Both>> edges;
    for (std::size_t first = 0; first + 2 < mesh.indices.size(); first += 3) {
        for (std::size_t corner = 0; corner < 3; ++corner) {
            const std::uint32_t from = mesh.indices[first + corner];
            const std::uint32_t to = mesh.indices[first + ((corner + 1) % 3)];
            const Edge edge{.from = spot(from, far), .to = spot(to, far)};
            const Key named = key(edge);
            if (named != turned_round(named)) {
                edges[named].push_back(
                    {.edge = edge, .near = {.from = spot(from, false), .to = spot(to, false)}});
            }
        }
    }
    Open open;
    for (const auto& [named, same] : edges) {
        const auto opposite = edges.find(turned_round(named));
        const std::size_t matched = opposite == edges.end() ? 0 : opposite->second.size();
        for (std::size_t spare = matched; spare < same.size(); ++spare) {
            const Both& both = same[spare];
            if (std::ranges::any_of(
                    holes, [&](const Hole& hole) { return hole.has_on_side(both.near); })) {
                open.holed += 1;
            } else if (tile.has_on_side(both.edge)) {
                open.sides.push_back(both.edge);
            } else {
                open.inside += 1;
            }
        }
    }
    return open;
}

// How many triangles of a tile of a map's land are drawn and not stood on,
// or stood on and not drawn: what is stood on is land::make_ground_faces, and it
// should be the very triangles of the tile as it is near at hand. Triangles
// that cover nothing are left out, and which way round one goes is not
// looked at.
std::size_t unlike_stood_on(const world::Land& land, world::Cell corner, std::int32_t across,
                            const render::MeshData& mesh) {
    using Corner = std::array<std::int64_t, 3>;
    using Three = std::array<Corner, 3>;
    std::map<Three, std::int64_t> count;
    const auto add = [&](std::array<Spot, 3> spots, std::int64_t by) {
        Three three{};
        for (std::size_t at = 0; at < 3; ++at) {
            for (std::size_t part = 0; part < 3; ++part) {
                three.at(at).at(part) = std::llround(spots.at(at).at(part) * 1024.0);
            }
        }
        std::ranges::sort(three);
        if (three[0] != three[1] && three[1] != three[2]) {
            count[three] += by;
        }
    };
    for (std::size_t first = 0; first + 2 < mesh.indices.size(); first += 3) {
        std::array<Spot, 3> spots{};
        for (std::size_t at = 0; at < 3; ++at) {
            const render::Vec3 position = mesh.vertices[mesh.indices[first + at]].position;
            spots.at(at) = {
                static_cast<double>(position.x),
                static_cast<double>(position.y),
                static_cast<double>(position.z),
            };
        }
        add(spots, 1);
    }
    const land::LandFaces faces = land::make_ground_faces(land, corner.x, corner.z, across, across);
    const double lift = static_cast<double>(faces.from.y) * kCell;
    for (const std::array<world::Vec3, 3>& triangle : faces.triangles) {
        std::array<Spot, 3> spots{};
        for (std::size_t at = 0; at < 3; ++at) {
            spots.at(at) = {
                static_cast<double>(triangle.at(at).x),
                static_cast<double>(triangle.at(at).y) + lift,
                static_cast<double>(triangle.at(at).z),
            };
        }
        add(spots, -1);
    }
    std::size_t unlike = 0;
    for (const auto& [three, times] : count) {
        unlike += static_cast<std::size_t>(std::abs(times));
    }
    return unlike;
}

// What was found of the tiles of one size of block.
struct Found {
    std::size_t tiles = 0;
    std::size_t triangles = 0;
    // For the nearest blocks of a map's land: triangles that are drawn and
    // not stood on, or stood on and not drawn.
    std::size_t unlike = 0;
    // Edges round the land's holes, which have no opposite as they should
    // not, near at hand.
    std::size_t holed = 0;
    // Edges inside tiles with no opposite, near and far.
    std::array<std::size_t, 2> open{};
    // The edges along the sides of tiles, near and far.
    std::array<std::vector<Edge>, 2> sides;
};

Found look_at(const world::Land& land, std::size_t level, const std::vector<world::Cell>& tiles) {
    const land::LandLevel drawn =
        land::get_level_area(land, static_cast<std::int32_t>(level), land.center);
    // How far a whole share of a corner's far shift is: see level_view.cpp.
    const double shift = static_cast<double>(2 * drawn.block_size) * kCell;
    const std::vector<Hole> holes = holes_of(land);
    Found found;
    for (const world::Cell corner : tiles) {
        const render::MeshData mesh = view::make_land_tile(land, level, corner);
        const Square tile{
            .x = static_cast<double>(corner.x - land.center.x) * kCell,
            .z = static_cast<double>(corner.z - land.center.z) * kCell,
            .across = static_cast<double>(land::kLandTile * drawn.block_size) * kCell,
        };
        found.tiles += 1;
        found.triangles += mesh.indices.size() / 3;
        if (level == 0 && land.map != nullptr) {
            found.unlike += unlike_stood_on(land, corner, land::kLandTile * drawn.block_size, mesh);
        }
        for (std::size_t far = 0; far < 2; ++far) {
            Open open = open_edges(mesh, tile, shift, far == 1, holes);
            found.holed += far == 0 ? open.holed : 0;
            found.open.at(far) += open.inside;
            found.sides.at(far).insert(found.sides.at(far).end(), open.sides.begin(),
                                       open.sides.end());
        }
    }
    return found;
}

// How many of the edges along the sides of tiles have no opposite in the
// tile next door: but for those on the outside of the size's square, and on
// the hole in it. Heights worked out in two tiles may be rounded differently,
// so one part either way is let pass.
std::size_t unmatched(const std::vector<Edge>& sides, const Square& outside,
                      const std::optional<Square>& hole) {
    std::map<Key, std::size_t> count;
    for (const Edge& edge : sides) {
        count[key(edge)] += 1;
    }
    const auto has_opposite = [&](const Edge& edge) {
        const Key back = turned_round(key(edge));
        for (std::int64_t from = -1; from <= 1; ++from) {
            for (std::int64_t to = -1; to <= 1; ++to) {
                if (count.contains(
                        {back[0], back[1] + from, back[2], back[3], back[4] + to, back[5]})) {
                    return true;
                }
            }
        }
        return false;
    };
    std::size_t alone = 0;
    for (const Edge& edge : sides) {
        const bool on_rim = outside.has_on_side(edge) || (hole && hole->has_on_side(edge));
        if (!on_rim && !has_opposite(edge)) {
            alone += 1;
        }
    }
    return alone;
}

// How high the highest of some edges is over each place along one side of a
// square: `side` is 0 for the west side, 1 for the east, 2 for the north and
// 3 for the south. Nothing where no edge is.
std::vector<std::optional<double>> top_along(const std::vector<Edge>& edges, const Square& square,
                                             std::size_t side) {
    const std::size_t across = side < 2 ? 0 : 2;
    const std::size_t along = side < 2 ? 2 : 0;
    const double line = (side < 2 ? square.x : square.z) + (side % 2 == 1 ? square.across : 0.0);
    const double start = side < 2 ? square.z : square.x;
    const auto looks = static_cast<std::size_t>(square.across * kLooks) + 1;
    std::vector<std::optional<double>> top(looks);
    for (const Edge& edge : edges) {
        if (std::abs(edge.from.at(across) - line) > 1.0e-3 ||
            std::abs(edge.to.at(across) - line) > 1.0e-3) {
            continue;
        }
        const bool forwards = edge.from.at(along) <= edge.to.at(along);
        const Spot& low = forwards ? edge.from : edge.to;
        const Spot& high = forwards ? edge.to : edge.from;
        const double from = (low.at(along) - start) * kLooks;
        const double to = (high.at(along) - start) * kLooks;
        const auto first = static_cast<std::size_t>(std::max(0.0, std::ceil(from - 1.0e-6)));
        for (std::size_t look = first; look < looks && static_cast<double>(look) <= to + 1.0e-6;
             ++look) {
            const double share =
                to - from < 1.0e-9 ? 0.5 : (static_cast<double>(look) - from) / (to - from);
            const double height = to - from < 1.0e-9 ? std::max(low[1], high[1])
                                                     : low[1] + ((high[1] - low[1]) * share);
            top.at(look) = std::max(top.at(look).value_or(height), height);
        }
    }
    return top;
}

// How many metres of the line round a size's square its far form and the
// next size's ground are further apart than they may be.
double apart(const std::vector<Edge>& far_sides, const std::vector<Edge>& next_sides,
             const Square& square) {
    double metres = 0.0;
    for (std::size_t side = 0; side < 4; ++side) {
        const std::vector<std::optional<double>> far = top_along(far_sides, square, side);
        const std::vector<std::optional<double>> next = top_along(next_sides, square, side);
        for (std::size_t look = 0; look < far.size(); ++look) {
            // Where either has nothing, the other is let be.
            const double here = far[look].value_or(next[look].value_or(0.0));
            if (std::abs(here - next[look].value_or(here)) > kAgree) {
                metres += 1.0 / kLooks;
            }
        }
    }
    return metres;
}

} // namespace

bool check_land_surface(const world::Land& land) {
    const std::vector<std::vector<world::Cell>> tiles = view::choose_land_tiles(land, land.center);
    // Each size of block on a thread of its own.
    std::vector<std::future<Found>> looking;
    looking.reserve(tiles.size());
    for (std::size_t level = 0; level < tiles.size(); ++level) {
        looking.push_back(std::async(std::launch::async, [&land, &tiles, level] {
            return look_at(land, level, tiles[level]);
        }));
    }
    std::vector<Found> found;
    found.reserve(tiles.size());
    for (std::future<Found>& each : looking) {
        found.push_back(each.get());
    }
    bool right = true;
    for (std::size_t level = 0; level < found.size(); ++level) {
        const land::LandLevel drawn =
            land::get_level_area(land, static_cast<std::int32_t>(level), land.center);
        const Square outside = square_of(drawn, land.center);
        const std::optional<Square> hole =
            level > 0
                ? std::optional(square_of(
                      land::get_level_area(land, static_cast<std::int32_t>(level) - 1, land.center),
                      land.center))
                : std::nullopt;
        const Found& here = found[level];
        const std::size_t between_near = unmatched(here.sides[0], outside, hole);
        const std::size_t between_far = unmatched(here.sides[1], outside, hole);
        const double to_next = level + 1 < found.size()
                                   ? apart(here.sides[1], found[level + 1].sides[0], outside)
                                   : 0.0;
        std::printf("blocks of %g m: %zu tiles, %zu triangles; edges with no opposite inside a "
                    "tile: %zu near, %zu far; between tiles: %zu near, %zu far; off the next size "
                    "along %.2f m of %.0f m; round holes: %zu\n",
                    static_cast<double>(drawn.block_size) * kCell, here.tiles, here.triangles,
                    here.open[0], here.open[1], between_near, between_far, to_next,
                    4.0 * outside.across, here.holed);
        right = right && here.open[0] == 0 && here.open[1] == 0 && between_near == 0 &&
                between_far == 0 && to_next <= 0.0;
    }
    std::printf("ersatsz: the land is drawn %s\n", right ? "without a gap" : "with gaps in it");
    if (land.map != nullptr) {
        std::printf("ersatsz: of the %zu triangles of the nearest blocks, %zu are not what is "
                    "stood on\n",
                    found.front().triangles, found.front().unlike);
        right = right && found.front().unlike == 0;
    }
    return right;
}

bool check_world_land(const char* map_path, std::optional<world::Cell> start, int block,
                      int levels) {
    std::optional<land::Map> read = land::load_map(map_path);
    if (!read || !land::can_make_land(*read)) {
        return false;
    }
    const land::MapLand map(std::move(*read));
    std::optional<game::OpenedWorld> opened = game::open_world(map, {
                                                                        .start = start,
                                                                        .save_folder = std::nullopt,
                                                                        .block = block,
                                                                        .levels = levels,
                                                                    });
    if (!opened || !opened->level.land) {
        return false;
    }
    // A player joins, so that their way is placed ahead of them: the land
    // is checked with the holes of those sites in it, and the character
    // stands where they come in.
    world::Level level = opened->level;
    session::Server host(game::create_host(
        std::move(opened->level), std::move(opened->state),
        std::shared_ptr<const land::MapLand>(std::shared_ptr<void>(), &map), false));
    host.get_link()->to_host.emplace_back(game::Join{.seat = 1, .character = {}, .name = {}});
    host.receive_messages();
    for (const session::HostMessage& told : host.get_link()->to_client) {
        if (const game::SiteShown* placed = std::get_if<game::SiteShown>(&told)) {
            level.land->holes.push_back(placed->site.hole);
        } else if (const game::Welcome* welcome = std::get_if<game::Welcome>(&told)) {
            level.start = welcome->start;
        }
    }
    if (!check_land_surface(*level.land)) {
        return false;
    }
    // A character at the start, left alone for two seconds.
    const physics::Runtime runtime;
    constexpr sim::CharacterId kWho = 1;
    sim::Simulation simulation(level.pieces, game::make_land_ground(*level.land));
    simulation.add_character(kWho, level.start);
    for (int tick = 0; tick < 120; ++tick) {
        simulation.step({});
    }
    const world::Position feet = simulation.get_character(kWho).feet;
    const world::Cell cell = world::get_cell(feet);
    const float top = static_cast<float>(land::get_ground_height(*level.land, feet)) /
                      static_cast<float>(world::kStepsPerMetre);
    const float height = world::get_offset(world::make_position({cell.x, 0, cell.z}), feet).y;
    // On steep ground its feet are over the ground and not on it: it is the
    // round of its bottom that touches, uphill of its middle, and it may be
    // sliding. So it is held if it has not fallen through and its feet are
    // no more than its bottom's roundness allows above the ground below
    // them, on a slope of anything up to seventy degrees.
    const bool stands =
        simulation.count_falls(kWho) == 0 && height - top > -0.1F && height - top < 0.7F;
    std::printf("ersatsz: a character at the start %s, %.2f m above the top of the ground%s\n",
                stands ? "is held up by the ground" : "is not held up by the ground",
                static_cast<double>(height - top),
                simulation.get_character(kWho).on_ground ? "" : ", not at rest");
    return stands;
}

} // namespace landcheck
