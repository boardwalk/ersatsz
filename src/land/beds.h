#pragma once

#include <compare>
#include <cstdint>
#include <vector>

namespace land {

// Beds of hard and soft rock: see docs/land.md. Heights are in 256ths of a
// metre, measured from the top of the old rock.
struct BedStack {
    std::int64_t period = 0;
    std::int64_t min_thickness = 0;
    std::int64_t max_thickness = 0;
    // In 256 periods, the number with a hard bed.
    std::uint32_t frequency = 0;
    std::uint64_t salt = 0;
};

constexpr std::int64_t kBedMetre = 256;
constexpr BedStack kGreatBeds = {
    .period = 600 * kBedMetre,
    .min_thickness = 80 * kBedMetre,
    .max_thickness = 180 * kBedMetre,
    .frequency = 170,
    .salt = 11,
};
constexpr BedStack kSmallBeds = {
    .period = 72 * kBedMetre,
    .min_thickness = 8 * kBedMetre,
    .max_thickness = 23 * kBedMetre,
    .frequency = 170,
    .salt = 23,
};

// Zero if the period has no hard bed.
[[nodiscard]] std::int64_t get_bed_thickness(const BedStack& stack, std::uint64_t seed,
                                             std::int64_t period);

[[nodiscard]] bool is_hard_rock(const BedStack& stack, std::uint64_t seed, std::int64_t height);

// A hollow is a quarter as high as its bed is thick, within these limits. Both
// zero means no hollows.
struct Hollows {
    std::int64_t min_height = 0;
    std::int64_t max_height = 0;
};
struct BeddedGround {
    std::int64_t height = 0;
    std::int64_t period = 0;
    bool has_bed = false;
    std::int64_t bed_bottom = 0;
    std::int64_t bed_thickness = 0;
    // The smooth ground above the point where the bed gives out.
    std::int64_t above_bed = 0;
    std::int64_t hollow_height = 0;
    std::int64_t above_bottom = 0;
};
// `smooth` is the ground if the rock were all one kind.
[[nodiscard]] BeddedGround compute_bedded_ground(const BedStack& stack, std::uint64_t seed,
                                                 std::int64_t smooth, Hollows hollows = {});

// The same for one period, carried on above and below it.
[[nodiscard]] std::int64_t compute_bedded_height(const BedStack& stack, std::uint64_t seed,
                                                 std::int64_t period, std::int64_t smooth,
                                                 Hollows hollows = {});

// Both stacks, the small beds in the ground that the great ones leave.
struct Bedding {
    std::uint64_t seed = 0;
    Hollows hollows;
    bool has_small_beds = true;
};

// The ground between one wall and the next, as a period of each stack.
struct Terrace {
    std::int64_t great = 0;
    std::int64_t small = 0;

    friend constexpr auto operator<=>(const Terrace&, const Terrace&) = default;
};
[[nodiscard]] Terrace find_terrace(const Bedding& beds, std::int64_t smooth);

// Carried on beyond the terrace's own walls.
[[nodiscard]] std::int64_t get_terrace_height(const Bedding& beds, Terrace terrace,
                                              std::int64_t smooth);

// The border between two terraces. Without a hard bed there is no wall, and
// `foot`, `top` and `roof` are equal.
struct BedEdge {
    // The lowest smooth ground that is on the upper terrace.
    std::int64_t height = 0;
    Terrace below;
    Terrace above;
    std::int64_t foot = 0;
    std::int64_t top = 0;
    // The bottom of the hard bed.
    std::int64_t roof = 0;
    bool is_great = false;
    // Below 65,536, and the same wherever the bed is met.
    std::uint32_t chance = 0;
};

// Lowest first: the edges above `from` and not above `to`.
[[nodiscard]] std::vector<BedEdge> find_bed_edges(const Bedding& beds, std::int64_t from,
                                                  std::int64_t to);

[[nodiscard]] BedEdge find_edge_below(const Bedding& beds, std::int64_t smooth);

[[nodiscard]] BedEdge find_edge_above(const Bedding& beds, std::int64_t smooth);

} // namespace land
