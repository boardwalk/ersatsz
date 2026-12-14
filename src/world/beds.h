#pragma once

#include <compare>
#include <cstdint>
#include <vector>

// Beds of rock: what the ground is made of under its skin, and what makes
// cliffs, ledges, flat-topped hills and overhangs of it.
//
// The rock of a country was laid down in beds, one on another, some hard and
// some soft. Here the beds come in periods: so many metres of soft rock with,
// more often than not, a hard bed on top of it. There are two stacks of them
// at once, great beds some hundreds of metres apart and small ones some tens
// of metres apart. Which periods have a hard bed and how thick it is come
// from the seed of the world, and are the same wherever that depth of rock
// is met.
//
// Heights here are bed heights: how far above the top of the old rock a
// place is, in parts of 256 of a metre of the beds' own measure. Everything
// that is rock is below that top, so they are less than nothing. The beds'
// measure is the generator's own, in which it wears the land before it
// settles how tall the land is to be; a map says how many true metres one of
// its metres is.
//
// The generator uses this to say how hard the rock is under each river. The
// game uses it to say where the ground is, given where the ground would be
// if the rock were all one kind: see `stepped`. And it uses it to say where
// the walls run: the ground between one wall and the next is a terrace, and
// a wall stands along the line where the smooth ground passes the height at
// which one terrace gives way to the next: see `Bedding`.
namespace world {

struct BedStack {
    // How far it is from the top of one hard bed to the top of the next.
    std::int64_t period = 0;
    // The thinnest and thickest a hard bed is.
    std::int64_t least = 0;
    std::int64_t most = 0;
    // How many periods in 256 have a hard bed.
    std::uint32_t often = 0;
    // What tells this stack's chances from another's.
    std::uint64_t salt = 0;
};

constexpr std::int64_t kBedMetre = 256;
// Great beds: a hard bed of 80 to 180 m in two periods of three, every 600 m.
constexpr BedStack kGreatBeds = {
    .period = 600 * kBedMetre,
    .least = 80 * kBedMetre,
    .most = 180 * kBedMetre,
    .often = 170,
    .salt = 11,
};
// Small beds: a hard bed of 8 to 23 m in two periods of three, every 72 m.
constexpr BedStack kSmallBeds = {
    .period = 72 * kBedMetre,
    .least = 8 * kBedMetre,
    .most = 23 * kBedMetre,
    .often = 170,
    .salt = 23,
};

// How thick the hard bed at the top of a period of a stack is: nothing if
// the period has none. Periods are numbered upwards, and the period a bed
// height is in is the height divided by the stack's period, rounded down.
[[nodiscard]] std::int64_t hard_bed(const BedStack& stack, std::uint64_t seed, std::int64_t period);

// Whether the rock at a bed height is in a hard bed of a stack.
[[nodiscard]] bool hard_at(const BedStack& stack, std::uint64_t seed, std::int64_t height);

// Where the ground is, where it would be at `smooth` if the rock were all
// one kind.
//
// The smooth ground says how far the wearing has got at a place. A hard bed
// stands until the smooth ground is down to its top, and then it is gone,
// all its thickness at once: so where the smooth ground crosses that height
// there is a wall, and beyond the wall the top of the bed is left standing
// nearly level. Soft rock goes as the smooth ground goes. And the soft rock
// just under a hard bed goes a little before the bed over it does, which
// leaves a hollow under the bed's edge: so the ground at the foot of a wall
// is lower than the bed's bottom by as much as the hollow is high, and the
// floor of the hollow is level with the ground it opens on to.
struct Hollows {
    // A hollow is a quarter as high as the bed over it is thick, and no
    // lower nor higher than these, in the beds' own measure. With nothing
    // for both there are no hollows.
    std::int64_t least = 0;
    std::int64_t most = 0;
};
struct Stepped {
    // How high the ground is: the top of whatever is highest there.
    std::int64_t height = 0;
    // The period the smooth ground is in.
    std::int64_t period = 0;
    // If there is a hard bed just under that period, and so under the
    // ground here: how high its bottom is, how thick it is, and how far the
    // smooth ground here is above the height at which the bed goes. A
    // hollow under the bed's edge reaches in as far as that last is less
    // than however deep hollows are made.
    bool bedded = false;
    std::int64_t bed_bottom = 0;
    std::int64_t bed_thick = 0;
    std::int64_t above = 0;
    // How high the hollow under that bed's edge is.
    std::int64_t hollow = 0;
    // How far the smooth ground is above the bottom of its period, bed or
    // no bed.
    std::int64_t above_bottom = 0;
};
[[nodiscard]] Stepped stepped(const BedStack& stack, std::uint64_t seed, std::int64_t smooth,
                              Hollows hollows = {});

// How high the ground of one period of a stack is, where the smooth ground
// is at `smooth`: the same as `stepped` says while the smooth ground is in
// that period, and carried on as it was going above and below it. The ground
// of each period is a sheet without a break in it, and the land is each
// sheet as far as the next one's wall.
[[nodiscard]] std::int64_t stepped_in(const BedStack& stack, std::uint64_t seed,
                                      std::int64_t period, std::int64_t smooth,
                                      Hollows hollows = {});

// Both stacks at once, as a land has them: the great beds, and the small
// beds in whatever ground the great beds leave. So where a wall of the great
// beds stands does not depend on the small beds, which are too small to show
// from far off and are left out there.
struct Bedding {
    std::uint64_t seed = 0;
    Hollows hollows;
    // Whether the small beds are in it.
    bool small = true;
};

// A terrace: the ground between one wall and the next. The periods of the
// great beds and of the small that the smooth ground is in. Going up, the
// smooth ground goes from each terrace to one that is more.
struct Terrace {
    std::int64_t great = 0;
    std::int64_t small = 0;

    friend constexpr auto operator<=>(const Terrace&, const Terrace&) = default;
};
[[nodiscard]] Terrace terrace_at(const Bedding& beds, std::int64_t smooth);

// How high the ground of a terrace is where the smooth ground is at
// `smooth`, carried on beyond the terrace's own walls.
[[nodiscard]] std::int64_t terrace_ground(const Bedding& beds, Terrace terrace,
                                          std::int64_t smooth);

// Where one terrace gives way to the next: the lowest the smooth ground is
// on the upper one, the two terraces, and how high the foot of the wall
// between them is, its top, and the bottom of the hard bed that makes it.
// All three are the same where there is no hard bed: the ground bends
// there, and does not break. `great` is whether the bed is one of the great
// ones. `chance` is a number of the bed's own, less than 65,536, from the
// seed of the world: the same all along the bed, wherever it is met, and
// what makes one bed's edge unlike another's.
struct BedEdge {
    std::int64_t at = 0;
    Terrace below;
    Terrace above;
    std::int64_t foot = 0;
    std::int64_t lip = 0;
    std::int64_t roof = 0;
    bool great = false;
    std::uint32_t chance = 0;
};

// The edges that the smooth ground passes on its way up from `from` to
// `to`, lowest first: those it is below at `from` and not at `to`.
[[nodiscard]] std::vector<BedEdge> bed_edges(const Bedding& beds, std::int64_t from,
                                             std::int64_t to);

// The edge at the bottom of the terrace that the smooth ground is on at
// `smooth`.
[[nodiscard]] BedEdge edge_under(const Bedding& beds, std::int64_t smooth);

// And the edge at the top of it.
[[nodiscard]] BedEdge edge_over(const Bedding& beds, std::int64_t smooth);

} // namespace world
