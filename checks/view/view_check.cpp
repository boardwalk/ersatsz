#include "view_check.h"
#include "chance/chance.h"
#include "dungeon/first.h"

#include "dungeon/awkward.h"
#include "dungeon/made.h"
#include "image/png.h"
#include "land/land.h"
#include "view/level_view.h"
#include "view/piece_mesh.h"
#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"
#include "world/spaces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace viewcheck {

namespace {

using render::Vec3;

// One pixel in this many, each way, is checked.
constexpr std::uint32_t kStride = 5;
// How far apart a line of sight is looked at where it passes through a cell
// with a slope in it, in metres. Every other cell is all air or all solid,
// and is looked at once.
constexpr float kStep = 0.01F;
// How far a colour may be from the one expected, as a share of the whole
// range, before it counts as wrong. As a distance this is about a third of a
// metre at most.
constexpr float kColourSlack = 0.09F;
// The renderer counts whatever is within a couple of millimetres of the side
// of a place as on the way in. Within this much of where a line of sight
// enters, the picture is not held to an answer.
constexpr float kHair = 0.02F;
// A picture is wrong if more than this share of its checked pixels are.
constexpr float kWrongShare = 0.004F;
// What the pictures show where a line of sight comes to nothing: a colour
// that is nothing like the dark of what a cut leaves out.
constexpr render::Color kBackground{1.0F, 0.0F, 1.0F};

// A dungeon as cells, to find what is at a point quickly: which cells a box
// built on the grid fills, and which other pieces reach into each cell. Its
// places are kept as the boxes they are. Points are in metres from the lowest corner of
// the grid.
class Grid {
public:
    explicit Grid(const world::Level& dungeon) : dungeon_(dungeon) {
        // The cells that the bounds of every piece reach into.
        const auto cells_of = [](const world::Piece& piece) {
            const world::Bounds bounds = world::bounds(piece);
            const world::Cell low = world::cell_of(bounds.low);
            const world::Cell end = world::cell_of(world::moved(bounds.low, bounds.size));
            // A piece that ends on a cell's corner does not reach into the
            // cell beyond.
            const world::Vec3 past =
                world::from_to(world::position_of(end), world::moved(bounds.low, bounds.size));
            return world::Box{
                .low = low,
                .size = end - low +
                        world::Cell(past.x > 0.0F ? 1 : 0, past.y > 0.0F ? 1 : 0,
                                    past.z > 0.0F ? 1 : 0),
            };
        };
        world::Cell low = cells_of(dungeon.pieces.front()).low;
        world::Cell high = low;
        for (const world::Piece& piece : dungeon.pieces) {
            const world::Box box = cells_of(piece);
            const world::Cell end = box.low + box.size;
            low = {std::min(low.x, box.low.x), std::min(low.y, box.low.y),
                   std::min(low.z, box.low.z)};
            high = {std::max(high.x, end.x), std::max(high.y, end.y), std::max(high.z, end.z)};
        }
        low_ = low;
        size_ = high - low;
        const std::size_t count = static_cast<std::size_t>(size_.x) *
                                  static_cast<std::size_t>(size_.y) *
                                  static_cast<std::size_t>(size_.z);
        full_.assign(count, 0);
        slopes_.assign(count, -1);
        for (std::size_t i = 0; i < dungeon.pieces.size(); ++i) {
            const world::Piece& piece = dungeon.pieces[i];
            const world::Box box = cells_of(piece);
            // Whether the piece's own box is whole cells, as it is for
            // anything built on the grid and not turned.
            const world::Vec3 size = world::to_metres(box.size);
            const bool whole =
                piece.turn == world::Turn{} &&
                world::from_to(world::position_of(box.low), piece.at) == world::Vec3() &&
                size == piece.size;
            if (whole && piece.shape == world::Shape::Box) {
                fill(full_, box, 1);
                continue;
            }
            if (whole && piece.shape == world::Shape::Ground) {
                // A block of ground fills every cell below its lowest corner.
                const auto filled = static_cast<std::int32_t>(
                    std::floor(*std::ranges::min_element(piece.tops) / world::kCellSize));
                fill(full_, {.low = box.low, .size = {box.size.x, filled, box.size.z}}, 1);
            }
            // Pieces may overlap, so a cell can have several pieces that
            // only partly fill it.
            each_cell(box, [&](std::size_t cell) {
                if (slopes_[cell] < 0) {
                    slopes_[cell] = static_cast<int>(ramps_.size());
                    ramps_.emplace_back();
                }
                ramps_[static_cast<std::size_t>(slopes_[cell])].push_back(i);
            });
        }
        // The spaces in order, and after them the open air.
        std::vector<world::Space> places = dungeon.spaces;
        places.push_back(dungeon.sky);
        for (const world::Space& place : places) {
            places_.emplace_back();
            for (const world::Box& box : place.boxes) {
                const world::Vec3 from = world::to_metres(box.low - low_);
                const world::Vec3 extent = world::to_metres(box.size);
                const Vec3 corner(from.x, from.y, from.z);
                places_.back().push_back(
                    {.low = corner, .high = corner + Vec3(extent.x, extent.y, extent.z)});
            }
        }
    }

    [[nodiscard]] world::Position origin() const {
        return world::position_of(low_);
    }
    [[nodiscard]] Vec3 size() const {
        const world::Vec3 metres = world::to_metres(size_);
        return {metres.x, metres.y, metres.z};
    }

    // Whether a point is inside something solid.
    [[nodiscard]] bool solid(Vec3 point) const {
        const std::optional<std::size_t> cell = cell_at(point);
        if (!cell) {
            return false;
        }
        if (full_[*cell] != 0) {
            return true;
        }
        if (slopes_[*cell] < 0) {
            return false;
        }
        return std::ranges::any_of(
            ramps_[static_cast<std::size_t>(slopes_[*cell])], [&](std::size_t index) {
                return world::inside(dungeon_.pieces[index],
                                     world::moved(origin(), {point.x, point.y, point.z}));
            });
    }

    // The boxes of a place: of a space, or with none given, of the open air.
    [[nodiscard]] const std::vector<render::Box>& boxes(view::Place place) const {
        return places_[place ? *place : places_.size() - 1];
    }

    // Whether a place is open to the sky, and so inside the open air.
    [[nodiscard]] bool open(view::Place place) const {
        return place && world::open_to_sky(dungeon_, *place);
    }

    // Whether a point is in a place.
    [[nodiscard]] bool in(view::Place place, Vec3 point) const {
        return std::ranges::any_of(boxes(place), [&point](const render::Box& box) {
            return point.x >= box.low.x && point.x < box.high.x && point.y >= box.low.y &&
                   point.y < box.high.y && point.z >= box.low.z && point.z < box.high.z;
        });
    }

    // Whether the cell a point is in is partly solid: it has a slope in it
    // and no box.
    [[nodiscard]] bool sloping(Vec3 point) const {
        const std::optional<std::size_t> cell = cell_at(point);
        return cell && full_[*cell] == 0 && slopes_[*cell] >= 0;
    }

    // Which cell a point is in, along each axis.
    [[nodiscard]] static std::array<int, 3> cell_of(Vec3 point) {
        return {
            static_cast<int>(std::floor(point.x / world::kCellSize)),
            static_cast<int>(std::floor(point.y / world::kCellSize)),
            static_cast<int>(std::floor(point.z / world::kCellSize)),
        };
    }

private:
    template <typename Do> void each_cell(const world::Box& box, const Do& what) const {
        const world::Cell from = box.low - low_;
        for (std::int32_t x = from.x; x < from.x + box.size.x; ++x) {
            for (std::int32_t y = from.y; y < from.y + box.size.y; ++y) {
                for (std::int32_t z = from.z; z < from.z + box.size.z; ++z) {
                    if (x >= 0 && y >= 0 && z >= 0 && x < size_.x && y < size_.y && z < size_.z) {
                        what(index(x, y, z));
                    }
                }
            }
        }
    }
    void fill(std::vector<int>& cells, const world::Box& box, int value) const {
        each_cell(box, [&cells, value](std::size_t cell) { cells[cell] = value; });
    }
    [[nodiscard]] std::size_t index(std::int32_t x, std::int32_t y, std::int32_t z) const {
        return (((static_cast<std::size_t>(y) * static_cast<std::size_t>(size_.z)) +
                 static_cast<std::size_t>(z)) *
                static_cast<std::size_t>(size_.x)) +
               static_cast<std::size_t>(x);
    }
    [[nodiscard]] std::optional<std::size_t> cell_at(Vec3 point) const {
        const std::array<int, 3> cell = cell_of(point);
        if (cell[0] < 0 || cell[1] < 0 || cell[2] < 0 || cell[0] >= size_.x || cell[1] >= size_.y ||
            cell[2] >= size_.z) {
            return std::nullopt;
        }
        return index(cell[0], cell[1], cell[2]);
    }

    const world::Level& dungeon_;
    world::Cell low_;
    world::Cell size_;
    // For each cell: whether a box fills it, and which list of ramps reaches
    // into it, if any does.
    std::vector<int> full_;
    std::vector<int> slopes_;
    std::vector<std::vector<std::size_t>> ramps_;
    // The boxes of each space, and last those of the open air.
    std::vector<std::vector<render::Box>> places_;
};

// The stretch of a line that is inside a box: how far along the line enters
// it and leaves it. A line that starts inside enters at nothing.
struct Stretch {
    float enter;
    float leave;
};

// The stretch of the line from `from` going `way` that is inside a box, if
// any of it is.
std::optional<Stretch> stretch_in(Vec3 from, Vec3 way, const render::Box& box) {
    const std::array<float, 3> start = {from.x, from.y, from.z};
    const std::array<float, 3> going = {way.x, way.y, way.z};
    const std::array<float, 3> low = {box.low.x, box.low.y, box.low.z};
    const std::array<float, 3> high = {box.high.x, box.high.y, box.high.z};
    Stretch stretch{.enter = 0.0F, .leave = 1.0e9F};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        if (std::abs(going.at(axis)) < 1.0e-9F) {
            if (start.at(axis) < low.at(axis) || start.at(axis) > high.at(axis)) {
                return std::nullopt;
            }
            continue;
        }
        const float a = (low.at(axis) - start.at(axis)) / going.at(axis);
        const float b = (high.at(axis) - start.at(axis)) / going.at(axis);
        stretch.enter = std::max(stretch.enter, std::min(a, b));
        stretch.leave = std::min(stretch.leave, std::max(a, b));
    }
    if (stretch.leave <= stretch.enter) {
        return std::nullopt;
    }
    return stretch;
}

// What a line of sight comes to.
struct Seen {
    // Whether it comes to a surface at all, and how far along that is. The
    // face of something solid that the view is cut through counts as one.
    bool surface = false;
    float distance = 0.0F;
    // Whether what it comes to cannot be told for sure: such a line of sight
    // is not checked.
    bool unsure = false;
    // Whether it enters the place looked into at all. One that does and
    // comes to nothing shows the background; one that does not shows what a
    // cut leaves out.
    bool entered = false;
};

// Follows lines of sight by the rule, through the pieces and places.
class Rule {
public:
    // Looking from `eye` into space `place`, or with none given, into the
    // open air. The view is cut into unless the camera is in the place, or
    // in the open air when the place is inside that.
    Rule(const Grid& grid, Vec3 eye, view::Place place)
        : grid_(grid), eye_(eye), place_(place),
          cut_(!grid.in(place, eye) && !(grid.open(place) && grid.in(view::Place(), eye))) {}

    [[nodiscard]] Seen follow(Vec3 direction) const {
        Seen seen = met(direction);
        seen.entered = !cut_ || passes(direction);
        return seen;
    }

private:
    // Whether a line of sight passes through the place anywhere.
    [[nodiscard]] bool passes(Vec3 direction) const {
        return std::ranges::any_of(grid_.boxes(place_), [&](const render::Box& box) {
            return stretch_in(eye_, direction, box).has_value();
        });
    }

    // What a line of sight meets.
    [[nodiscard]] Seen met(Vec3 direction) const {
        // A camera that is inside something solid, with nothing cut away,
        // sees what any renderer shows from inside a thing. The rule does
        // not say what that is.
        if (!cut_ && grid_.solid(eye_)) {
            return {.surface = false, .distance = 0.0F, .unsure = true};
        }
        Walk walk{
            .direction = direction,
            .entered = !cut_,
            // A line that starts inside something solid meets nothing until
            // it has come out into the air.
            .was_solid = true,
            .before = 0.0F,
        };
        // Where the line is inside the grid at all.
        const std::optional<Stretch> within =
            stretch_in(eye_, direction, {.low = {}, .high = grid_.size()});
        if (!within) {
            return {};
        }
        if (within->enter > 0.0F) {
            // Outside the grid there is only air.
            if (const std::optional<Seen> seen = look(walk, within->enter * 0.5F)) {
                return *seen;
            }
        }
        // The line is looked at once in every cell it passes through, cell
        // after cell, so nothing it passes through is missed however thin.
        float along = within->enter;
        while (along < within->leave) {
            const float next = cell_end(direction, along, within->leave);
            const Vec3 inside = eye_ + (direction * (along + 1.0e-4F));
            const int looks = grid_.sloping(inside)
                                  ? std::max(1, static_cast<int>(std::ceil((next - along) / kStep)))
                                  : 1;
            for (int i = 0; i < looks; ++i) {
                const float at =
                    along +
                    ((next - along) * ((static_cast<float>(i) + 0.5F) / static_cast<float>(looks)));
                if (const std::optional<Seen> seen = look(walk, at)) {
                    return *seen;
                }
            }
            along = next;
        }
        return {};
    }

    // How far along a line it leaves the cell that it is in just past
    // `along`, or `leave` if that comes first.
    [[nodiscard]] float cell_end(Vec3 direction, float along, float leave) const {
        const std::array<int, 3> cell = Grid::cell_of(eye_ + (direction * (along + 1.0e-4F)));
        const std::array<float, 3> from = {eye_.x, eye_.y, eye_.z};
        const std::array<float, 3> way = {direction.x, direction.y, direction.z};
        float next = leave;
        for (std::size_t axis = 0; axis < 3; ++axis) {
            if (std::abs(way.at(axis)) < 1.0e-9F) {
                continue;
            }
            const float edge = static_cast<float>(cell.at(axis) + (way.at(axis) > 0.0F ? 1 : 0)) *
                               world::kCellSize;
            const float at = (edge - from.at(axis)) / way.at(axis);
            if (at > along + 1.0e-5F) {
                next = std::min(next, at);
            }
        }
        return next;
    }

    struct Walk {
        Vec3 direction;
        // Whether the line has entered the place yet. One that is not cut
        // counts as having entered where it starts.
        bool entered;
        bool was_solid;
        // How far along the line it was last looked at.
        float before;
        // How far along the line it entered the place, if the view is cut.
        float entry = -1.0F;
    };

    // Looks at the line at one place further along it than the last. Says
    // what the line comes to, if it comes to something here.
    [[nodiscard]] std::optional<Seen> look(Walk& walk, float along) const {
        const Vec3 point = eye_ + (walk.direction * along);
        if (!walk.entered) {
            // Whatever is met before the place is left out.
            if (!grid_.in(place_, point)) {
                walk.before = along;
                return std::nullopt;
            }
            walk.entered = true;
            const float entry = between(walk.direction, walk.before, along,
                                        [this](Vec3 at) { return grid_.in(place_, at); });
            // Entering inside something solid shows its cut face. Whatever
            // is within a hair of where the line enters counts as on the way
            // in, so right at the side of the place, and right in front of
            // the camera, the picture is not held to either answer.
            walk.entry = entry;
            const bool solid = grid_.solid(eye_ + (walk.direction * (entry + kHair)));
            const bool unsure =
                entry < 0.3F ||
                solid != grid_.solid(eye_ + (walk.direction * (entry + (kHair * 0.1F)))) ||
                solid != grid_.solid(eye_ + (walk.direction * (entry + (kHair * 2.0F))));
            if (solid || unsure) {
                return Seen{.surface = true, .distance = entry, .unsure = unsure};
            }
            walk.was_solid = false;
            walk.before = entry + kHair;
        }
        const bool solid = grid_.solid(point);
        std::optional<Seen> seen;
        if (solid && !walk.was_solid) {
            const float distance = between(walk.direction, walk.before, along,
                                           [this](Vec3 at) { return grid_.solid(at); });
            seen = Seen{
                .surface = true,
                .distance = distance,
                .unsure = walk.entry >= 0.0F && distance - walk.entry < kHair * 2.0F,
            };
        }
        walk.was_solid = solid;
        walk.before = along;
        return seen;
    }

    // Where between two places on a line something becomes so: it is not so
    // at the first and is so at the second.
    template <typename Is>
    [[nodiscard]] float between(Vec3 direction, float not_yet, float by_now, const Is& is) const {
        for (int i = 0; i < 16; ++i) {
            const float middle = (not_yet + by_now) * 0.5F;
            if (is(eye_ + (direction * middle))) {
                by_now = middle;
            } else {
                not_yet = middle;
            }
        }
        return by_now;
    }

    const Grid& grid_;
    Vec3 eye_;
    view::Place place_;
    // Whether the view is cut into: it looks into a place the camera is not
    // in.
    bool cut_;
};

// The colour a surface at a point is given when surfaces are coloured by
// where they are.
Vec3 position_colour(Vec3 point) {
    const auto wave = [](float value) {
        const float turn = value / render::kPositionWave;
        return std::abs(((turn - std::floor(turn)) * 2.0F) - 1.0F);
    };
    return {wave(point.x), wave(point.y), wave(point.z)};
}

// A byte of a saved picture as the brightness it stands for.
float brightness(std::uint8_t byte) {
    const float encoded = static_cast<float>(byte) / 255.0F;
    return encoded <= 0.04045F ? encoded / 12.92F : std::pow((encoded + 0.055F) / 1.055F, 2.4F);
}

// One picture to check.
struct Case {
    view::Place place;
    world::Position eye;
    world::Position target;
};

struct Verdict {
    std::uint32_t checked = 0;
    std::uint32_t wrong = 0;
};

class Checker {
public:
    Checker(render::Renderer& renderer, const world::Level& dungeon)
        : renderer_(renderer), dungeon_(dungeon),
          meshes_(view::add_meshes(renderer, dungeon, kViews)),
          pieces_(renderer, render::Group::Solids, kViews), grid_(dungeon) {
        pieces_.keep(view::piece_instances(meshes_));
    }

    // A camera anywhere, looking at a point in a space or in the open air.
    // Now and then it is up in the open air itself, looking at anything.
    [[nodiscard]] Case some_case(chance::Stream& random) const {
        const auto between = [&random](float low, float high) {
            return low + ((high - low) * random.unit());
        };
        const Vec3 size = grid_.size();
        const auto anywhere = [&] {
            return Vec3(between(0.0F, size.x), between(0.0F, size.y), between(0.0F, size.z));
        };
        const auto at = [this](Vec3 point) {
            return world::moved(grid_.origin(), {point.x, point.y, point.z});
        };
        if (between(0.0F, 1.0F) < 0.12F) {
            // From somewhere in the air above everything.
            const Vec3 eye(between(0.0F, size.x), size.y + between(0.5F, 12.0F),
                           between(0.0F, size.z));
            return {.place = {}, .eye = at(eye), .target = at(anywhere())};
        }
        // One of the spaces, or one past the last of them for the open air.
        const std::size_t chosen =
            random.below(static_cast<std::uint32_t>(dungeon_.spaces.size() + 1));
        const view::Place place =
            chosen < dungeon_.spaces.size() ? view::Place(chosen) : view::Place();
        const std::vector<render::Box>& boxes = grid_.boxes(place);
        const render::Box& box = boxes[random.below(static_cast<std::uint32_t>(boxes.size()))];
        // The air over everything goes on a long way: the part of it looked
        // at is the part over the dungeon, and not far up.
        const Vec3 low(std::max(box.low.x, 0.0F), std::max(box.low.y, 0.0F),
                       std::max(box.low.z, 0.0F));
        const Vec3 high(std::min(box.high.x, size.x), std::min(box.high.y, size.y + 3.0F),
                        std::min(box.high.z, size.z));
        const Vec3 target(between(low.x, high.x), between(low.y, high.y), between(low.z, high.z));
        const float turn = between(0.0F, 6.2832F);
        const float tilt = between(0.03F, 1.5F);
        const float distance = between(2.0F, 30.0F);
        const Vec3 eye = target + (Vec3(std::cos(tilt) * std::sin(turn), std::sin(tilt),
                                        std::cos(tilt) * std::cos(turn)) *
                                   distance);
        return {.place = place, .eye = at(eye), .target = at(target)};
    }

    // Draws the picture and compares it with the rule. A picture that is
    // wrong is saved to `path`.
    Verdict check(const Case& what, const std::string& path) {
        // Measured as the game measures: from the sector looked into.
        const world::Position view = world::position_of(world::first_cell(what.target.sector));
        const auto seen = [&view](const world::Position& position) {
            const world::Vec3 at = world::from_to(view, position);
            return Vec3(at.x, at.y, at.z);
        };
        render::Scene scene;
        scene.origin = {
            std::int64_t{view.sector.x} * world::kSectorSize,
            std::int64_t{view.sector.y} * world::kSectorSize,
            std::int64_t{view.sector.z} * world::kSectorSize,
        };
        scene.camera.position = seen(what.eye);
        scene.camera.target = seen(what.target);
        scene.background = kBackground;
        scene.positions = true;
        scene.view = view_into(dungeon_, meshes_, what.place, what.eye, what.eye, view, 0);
        render::Picture picture;
        picture.panes.push_back({.scene = scene});
        if (!renderer_.draw(picture)) {
            std::fprintf(stderr, "ersatsz: %s\n", renderer_.error().c_str());
            return {.checked = 0, .wrong = 1};
        }
        const render::Image image = renderer_.read_pixels();

        // The camera as the renderer has it.
        const Vec3 forward = render::normalize(scene.camera.target - scene.camera.position);
        const Vec3 side = render::normalize(render::cross(forward, Vec3(0.0F, 1.0F, 0.0F)));
        const Vec3 above = render::cross(side, forward);
        const float reach = std::tan(scene.camera.fov_y_radians * 0.5F);
        const float aspect =
            static_cast<float>(image.size.width) / static_cast<float>(image.size.height);
        const auto towards = [&](float x, float y) {
            const float across = ((x / static_cast<float>(image.size.width)) * 2.0F) - 1.0F;
            const float down = ((y / static_cast<float>(image.size.height)) * 2.0F) - 1.0F;
            return render::normalize(forward + (side * (across * aspect * reach)) +
                                     (above * (-down * reach)));
        };

        const world::Vec3 eye_in_grid = world::from_to(grid_.origin(), what.eye);
        const Vec3 eye(eye_in_grid.x, eye_in_grid.y, eye_in_grid.z);
        const Vec3 grid_seen = seen(grid_.origin());
        const Rule rule(grid_, eye, what.place);
        Verdict verdict;
        render::Image marked = image;
        std::string notes;
        for (std::uint32_t y = kStride / 2; y < image.size.height; y += kStride) {
            for (std::uint32_t x = kStride / 2; x < image.size.width; x += kStride) {
                const float px = static_cast<float>(x) + 0.5F;
                const float py = static_cast<float>(y) + 0.5F;
                const Vec3 direction = towards(px, py);
                const Seen middle = rule.follow(direction);
                if (middle.unsure || !steady(rule, middle, towards, px, py) ||
                    (middle.surface && middle.distance * render::dot(direction, forward) <
                                           scene.camera.near * 2.0F)) {
                    continue;
                }
                const std::size_t at = ((static_cast<std::size_t>(y) * image.size.width) + x) * 4;
                const Vec3 point = eye + (direction * middle.distance);
                verdict.checked += 1;
                if (!differs(image, at, expected(middle, grid_seen + point))) {
                    continue;
                }
                verdict.wrong += 1;
                // Marked red where a surface was expected, and blue where
                // nothing was.
                marked.rgba[at] = middle.surface ? 255 : 0;
                marked.rgba[at + 1] = 0;
                marked.rgba[at + 2] = middle.surface ? 0 : 255;
                if (verdict.wrong <= 3) {
                    notes += note(x, y, middle, point);
                }
            }
        }
        if (wrong(verdict)) {
            std::error_code failed;
            std::filesystem::create_directories(std::filesystem::path(path).parent_path(), failed);
            image::save_png(marked.size.width, marked.size.height, marked.rgba, image::Layout::Rgba,
                            path.c_str());
            std::fputs(notes.c_str(), stdout);
        }
        return verdict;
    }

    [[nodiscard]] static bool wrong(const Verdict& verdict) {
        return static_cast<float>(verdict.wrong) >
               static_cast<float>(verdict.checked) * kWrongShare;
    }

private:
    // The colour a line of sight should show. `where` is where the surface it
    // comes to is, in the scene.
    [[nodiscard]] static Vec3 expected(const Seen& seen, Vec3 where) {
        if (seen.surface) {
            return position_colour(where);
        }
        const render::Color nothing = seen.entered ? kBackground : view::kDark;
        return {nothing.r, nothing.g, nothing.b};
    }

    // Whether a pixel of a picture is too far from the colour expected.
    [[nodiscard]] static bool differs(const render::Image& image, std::size_t at, Vec3 expected) {
        const Vec3 off = Vec3(brightness(image.rgba[at]), brightness(image.rgba[at + 1]),
                              brightness(image.rgba[at + 2])) -
                         expected;
        return std::abs(off.x) > kColourSlack || std::abs(off.y) > kColourSlack ||
               std::abs(off.z) > kColourSlack;
    }

    // A line about a wrong pixel. `point` is where the surface expected is,
    // in the grid.
    [[nodiscard]] static std::string note(std::uint32_t x, std::uint32_t y, const Seen& seen,
                                          Vec3 point) {
        std::array<char, 200> text{};
        std::snprintf(text.data(), text.size(),
                      "    at pixel (%u, %u): expected %s %.2f m away at (%.2f, %.2f, %.2f) in "
                      "the grid\n",
                      x, y, seen.surface ? "a surface" : "nothing",
                      static_cast<double>(seen.distance), static_cast<double>(point.x),
                      static_cast<double>(point.y), static_cast<double>(point.z));
        return text.data();
    }

    // Whether the lines of sight just round a pixel come to much the same as
    // the one through its middle. If not, the pixel is on an edge, or shows
    // a surface so nearly edge on that it is as thin as one.
    template <typename Towards>
    [[nodiscard]] static bool steady(const Rule& rule, const Seen& middle, const Towards& towards,
                                     float x, float y) {
        constexpr float kRound = 0.8F;
        for (const float dx : {-kRound, kRound}) {
            for (const float dy : {-kRound, kRound}) {
                const Seen corner = rule.follow(towards(x + dx, y + dy));
                if (corner.unsure || corner.surface != middle.surface ||
                    corner.entered != middle.entered ||
                    std::abs(corner.distance - middle.distance) >
                        (middle.distance * 0.008F) + 0.03F) {
                    return false;
                }
            }
        }
        return true;
    }

    // The one view drawn, with its bit, and what it draws of the dungeon.
    static constexpr std::uint32_t kViews = 1;
    render::Renderer& renderer_;
    const world::Level& dungeon_;
    view::LevelMeshes meshes_;
    view::Kept pieces_;
    Grid grid_;
};

} // namespace

bool check_views(render::Renderer& renderer, std::uint64_t cases) {
    std::vector<dungeon::Awkward> dungeons = dungeon::awkward_dungeons(dungeon::kFirstDungeonBase);
    dungeons.insert(
        dungeons.begin(),
        {.name = "first", .dungeon = dungeon::first_dungeon(dungeon::kFirstDungeonBase)});
    // Ground with a height at each corner, a cave under it and an arch on it.
    dungeons.push_back({.name = "land", .dungeon = land::trial_land({6000, 0, 2000}, 96, 4, 1)});
    // Dungeons made by rule, which have tall rooms with a passage coming
    // out high in a wall, and passages with bends and ramps. The last two
    // have one hollow over another.
    for (const std::uint64_t seed : {1ULL, 3ULL, 8ULL}) {
        dungeons.push_back({
            .name = "made" + std::to_string(seed),
            .dungeon =
                dungeon::made_dungeon(seed, dungeon::made_envelope(dungeon::kFirstDungeonBase))
                    .dungeon,
        });
    }
    // Wrong pictures go outside the folder the check is run from, in one that
    // is made only when there is a picture to save.
    std::error_code failed;
    const std::filesystem::path folder =
        std::filesystem::temp_directory_path(failed) / "ersatsz-viewcheck";
    bool all_right = true;
    for (const dungeon::Awkward& level : dungeons) {
        Checker checker(renderer, level.dungeon);
        // The same cameras every time, so that a wrong picture can be found
        // again.
        chance::Stream random(20261212);
        std::uint64_t wrong_pictures = 0;
        std::uint64_t checked = 0;
        std::uint64_t wrong = 0;
        for (std::uint64_t i = 0; i < cases; ++i) {
            const Case what = checker.some_case(random);
            const std::string path =
                (folder / ("viewcheck-" + level.name + "-" + std::to_string(i) + ".png")).string();
            const Verdict verdict = checker.check(what, path);
            checked += verdict.checked;
            wrong += verdict.wrong;
            if (Checker::wrong(verdict)) {
                wrong_pictures += 1;
                const world::Vec3 eye = world::from_to(level.dungeon.start, what.eye);
                const world::Vec3 target = world::from_to(level.dungeon.start, what.target);
                std::printf("  %s picture %llu is wrong at %u of %u pixels checked: looking into "
                            "%d from (%.2f, %.2f, %.2f) at (%.2f, %.2f, %.2f) from the start; "
                            "saved %s\n",
                            level.name.c_str(), static_cast<unsigned long long>(i), verdict.wrong,
                            verdict.checked, what.place ? static_cast<int>(*what.place) : -1,
                            static_cast<double>(eye.x), static_cast<double>(eye.y),
                            static_cast<double>(eye.z), static_cast<double>(target.x),
                            static_cast<double>(target.y), static_cast<double>(target.z),
                            path.c_str());
            }
        }
        std::printf("ersatsz: %s: %llu of %llu pictures wrong; %llu of %llu pixels checked were "
                    "wrong\n",
                    level.name.c_str(), static_cast<unsigned long long>(wrong_pictures),
                    static_cast<unsigned long long>(cases), static_cast<unsigned long long>(wrong),
                    static_cast<unsigned long long>(checked));
        all_right = all_right && wrong_pictures == 0;
    }
    return all_right;
}

} // namespace viewcheck
