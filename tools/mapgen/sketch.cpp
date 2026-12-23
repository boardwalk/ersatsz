#include "sketch.h"

#include "chance/chance.h"
#include "noise.h"
#include "rows.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace mapgen {

namespace {

// Lengths here are parts of the way round the world unless they say metres.

struct Plate {
    float u = 0;
    float v = 0;
    // Which way it drifts and how fast, one at the most.
    float drift_u = 0;
    float drift_v = 0;
    // More is more surely land: over nothing is continent, under it ocean
    // floor.
    float crust = 0;
    // How big it is against the others: a place belongs to the plate it is
    // nearest to when each plate's distance is divided by this.
    float size = 1;

    [[nodiscard]] bool continent() const {
        return crust > 0;
    }
};

float short_way(float apart) {
    return apart - std::round(apart);
}

float between(const Plate& a, const Plate& b) {
    return std::hypot(short_way(b.u - a.u), short_way(b.v - a.v));
}

// Plates are dropped at random, but each is the one of a few tries that is
// furthest from those already down, so that none is a sliver.
std::vector<Plate> drop_plates(const SketchSettings& settings) {
    // One step on from the seed scrambled, as it has always begun, so that a
    // seed still makes the world it made.
    chance::Stream random(chance::scramble(settings.seed) + chance::kStep);
    std::vector<Plate> plates;
    for (std::int32_t plate = 0; plate < settings.plates; ++plate) {
        Plate best;
        float best_room = -1;
        for (int attempt = 0; attempt < 5; ++attempt) {
            const Plate tried = {.u = random.choose_fraction(), .v = random.choose_fraction()};
            float room = 2;
            for (const Plate& other : plates) {
                room = std::min(room, between(tried, other) / other.size);
            }
            if (room > best_room) {
                best_room = room;
                best = tried;
            }
        }
        const float turn = random.choose_fraction() * 6.2831853F;
        const float speed = 0.3F + (0.7F * random.choose_fraction());
        best.drift_u = std::cos(turn) * speed;
        best.drift_v = std::sin(turn) * speed;
        // A few plates are very big, and many small. The big ones are
        // mostly ocean floor, so that the land is in several pieces with
        // sea between and not all run together.
        const float bell =
            random.choose_fraction() + random.choose_fraction() + random.choose_fraction() - 1.5F;
        best.size = std::clamp(std::exp(1.1F * bell), 0.45F, 2.2F);
        const float thick = 0.35F + (0.65F * random.choose_fraction());
        float continent = 0.55F;
        if (best.size > 1.3F) {
            continent = 0.22F;
        } else if (best.size > 0.8F) {
            continent = 0.4F;
        }
        best.crust = random.choose_fraction() < continent ? thick : -thick;
        plates.push_back(best);
    }
    return plates;
}

float smooth(float t) {
    t = std::clamp(t, 0.0F, 1.0F);
    return t * t * (3.0F - (2.0F * t));
}

// One at nothing, falling smoothly to nothing at `width` and beyond.
float hump(float from_peak, float width) {
    const float t = std::min(std::abs(from_peak) / width, 1.0F);
    return (1.0F - (t * t)) * (1.0F - (t * t));
}

// What one square of the sketch is, before the sea level is chosen.
struct Spot {
    // More is more surely land.
    float crust = 0;
    // How fast it rises where plates meet, one at the most.
    float pushed = 0;
    // How fast it sinks where plates meet.
    float sunk = 0;
    // How fast it rises if it is land away from where plates meet. Less
    // than nothing is sinking.
    float swell = 0;
    // How many metres it is lifted late on, if it is land.
    float late = 0;
    // How easily its rock wears, against the usual.
    float soft = 1;
    // Unevenness in the ground it starts with, nothing to one.
    float rough = 0;
    // How deep its rock is in beds, in metres.
    float cover = 0;
    std::uint8_t plate = 0;
};

// What the meeting of two plates does to a place beside their edge.
struct Edge {
    float pushed = 0;
    float sunk = 0;
    // Metres of lift late on.
    float late = 0;
};

constexpr float kMetres = static_cast<float>(kWorldMetres);

// One from `from` to `to`, falling smoothly to nothing over `fade` either
// side.
float band(float at, float from, float to, float fade) {
    return smooth(((at - from) / fade) + 1.0F) * smooth(((to - at) / fade) + 1.0F);
}

// What happens beside the edge between plate `here` and plate `there`, at a
// place on `here` that is `to_edge` metres from the edge. Of two plates of
// the same kind that run into each other, the `first` rides over the other.
Edge beside_edge(const Plate& here, const Plate& there, bool first, float to_edge) {
    const float apart = between(here, there);
    const float towards_u = short_way(there.u - here.u) / apart;
    const float towards_v = short_way(there.v - here.v) / apart;
    // How fast the two close on each other. Plates seldom meet head on at
    // full speed, so a good deal less than that counts as the most.
    const float closing = std::clamp((((here.drift_u - there.drift_u) * towards_u) +
                                      ((here.drift_v - there.drift_v) * towards_v)) *
                                         0.85F,
                                     -1.0F, 1.0F);
    constexpr float kKm = 1000.0F;
    if (closing < 0) {
        if (here.continent() && there.continent()) {
            // Two continents pulling apart: a long narrow valley sinks
            // between shoulders that rise a little.
            return {
                .pushed = -closing * 0.06F * hump(to_edge - (130 * kKm), 90 * kKm),
                .sunk = -closing * 0.12F * hump(to_edge, 60 * kKm),
            };
        }
        return {};
    }
    if (here.continent() && there.continent()) {
        if (first) {
            // The one on top: a range at the edge, and high ground a long
            // way back from it.
            return {
                .pushed = closing * hump(to_edge, 450 * kKm),
                .late = closing * 5000.0F * band(to_edge, 150 * kKm, 1000 * kKm, 300 * kKm),
            };
        }
        // The one underneath: a range, and beyond it a trough where the
        // weight of the range bends the plate down.
        return {
            .pushed = closing * hump(to_edge, 300 * kKm),
            .sunk = closing * 0.035F * hump(to_edge - (480 * kKm), 220 * kKm),
        };
    }
    if (here.continent()) {
        // Ocean floor going under a continent: a range along the coast and
        // a trough behind it.
        return {
            .pushed = closing * 0.9F * hump(to_edge - (250 * kKm), 250 * kKm),
            .sunk = closing * 0.025F * hump(to_edge - (900 * kKm), 220 * kKm),
            .late = closing * 3500.0F * band(to_edge, 300 * kKm, 700 * kKm, 200 * kKm),
        };
    }
    if (!there.continent() && first) {
        return {.pushed = closing * 0.7F * hump(to_edge - (150 * kKm), 100 * kKm)};
    }
    return {};
}

Spot spot_at(const std::vector<Plate>& plates, std::uint64_t seed, float u, float v) {
    // The edges of the plates are bent, so that they are not straight lines.
    constexpr float kBend = 0.06F;
    const float bent_u = u + (kBend * layered(u, v, 2, 8, seed + 100, 0.55F));
    const float bent_v = v + (kBend * layered(u, v, 2, 8, seed + 200, 0.55F));

    std::array<float, kMostPlates> away{};
    std::size_t nearest = 0;
    for (std::size_t plate = 0; plate < plates.size(); ++plate) {
        away[plate] =
            std::hypot(short_way(bent_u - plates[plate].u), short_way(bent_v - plates[plate].v)) /
            plates[plate].size;
        if (away[plate] < away[nearest]) {
            nearest = plate;
        }
    }

    // Continent shades into ocean floor over a thousand kilometres or so, and
    // within that it is the unevenness of the crust that draws the coast.
    constexpr float kShade = 0.03F;
    float weight = 0;
    float crust = 0;
    float pushed = 0;
    float sunk = 0;
    float late = 0;
    const Plate& here = plates[nearest];
    for (std::size_t plate = 0; plate < plates.size(); ++plate) {
        const float further = away[plate] - away[nearest];
        if (further > 0.25F) {
            continue;
        }
        const float share = std::exp(-further / kShade);
        weight += share;
        crust += share * plates[plate].crust;
        if (plate != nearest) {
            // Near the edge, and that is where it matters, this is how far
            // off the edge is.
            const float to_edge = further * here.size * plates[plate].size /
                                  (here.size + plates[plate].size) * kMetres;
            const Edge edge = beside_edge(here, plates[plate], nearest < plate, to_edge);
            pushed += edge.pushed;
            sunk += edge.sunk;
            late += edge.late;
        }
    }

    // A range is not the same height all along, and islands come in a broken
    // line.
    const float along = std::clamp(0.55F + (1.1F * layered(u, v, 8, 4, seed + 300)), 0.05F, 1.3F);
    const float broken =
        here.continent() ? 1.0F
                         : std::clamp((2.5F * layered(u, v, 32, 3, seed + 400)) - 0.1F, 0.0F, 1.0F);
    // Away from the edges of plates most of a continent hardly moves. Some
    // broad parts of it rise, some sink, and here and there it still rises a
    // little along the line of a range that is long worn down.
    const float province = layered(u, v, 4, 3, seed + 600);
    const float rising = 0.12F * smooth((province - 0.05F) / 0.4F);
    // The parts lifted late have ragged edges, and are not all as high.
    const float ragged = province + (0.1F * layered(u, v, 32, 4, seed + 1000));
    const float lifted =
        smooth((ragged - 0.12F) / 0.1F) *
        (800.0F + (1700.0F * std::clamp(0.5F + layered(u, v, 2, 2, seed + 1100), 0.0F, 1.0F)));
    // High ground behind a range comes and goes along it.
    const float behind = std::clamp((2.0F * along) - 0.2F, 0.0F, 1.0F);
    const float sinking = 0.013F * smooth((-province - 0.25F) / 0.25F);
    // Troughs and rifts are deeper in some stretches than others.
    const float deep = std::clamp(0.5F + (1.5F * layered(u, v, 16, 3, seed + 900)), 0.0F, 1.5F);
    const float line = 1.0F - std::abs(layered(u, v, 8, 3, seed + 700));
    const float old =
        std::clamp(0.3F + layered(u, v, 2, 3, seed + 800), 0.0F, 1.0F) * line * line * line * line;
    return {
        .crust = (crust / weight) + (1.1F * layered(u, v, 4, 8, seed + 500, 0.6F)),
        .pushed = std::min(pushed, 1.0F) * along * broken,
        .sunk = sunk * deep,
        .swell = 0.03F + rising - sinking + (0.2F * old),
        .late = std::max(lifted, late * behind),
        // Rock differs from one country to the next, and in bands within a
        // country.
        .soft = std::exp((1.1F * layered(u, v, 16, 2, seed + 1200)) +
                         (0.9F * layered(u, v, 128, 3, seed + 1300))),
        .rough = std::clamp(0.5F + layered(u, v, 256, 3, seed + 1400), 0.0F, 1.0F),
        // Beds lie thick over some countries and thin over others, and over
        // about a third of the world there are none: old hard rock at the
        // surface.
        .cover = 5000.0F * std::max(0.3F + (1.2F * layered(u, v, 4, 3, seed + 1500)), 0.0F),
        .plate = static_cast<std::uint8_t>(nearest),
    };
}

// How high a square starts, from how far its crust is over or under the line
// between land and sea.
float starting_height(float over, float roughness) {
    if (over > 0) {
        return 5.0F + (250.0F * std::min(over, 1.5F)) + (20.0F * roughness);
    }
    // A shallow shelf, then down to the deep.
    return -(2.0F + (150.0F * smooth(-over / 0.06F)) + (3600.0F * smooth((-over - 0.04F) / 0.5F)));
}

} // namespace

Sketch make_sketch(const Grid& grid, const SketchSettings& settings) {
    const std::vector<Plate> plates = drop_plates(settings);
    const std::size_t count = grid.count();
    Sketch sketch = {
        .ground = std::vector<float>(count),
        .uplift = std::vector<float>(count),
        .late = std::vector<float>(count),
        .soft = std::vector<float>(count),
        .cover = std::vector<float>(count),
        .plate = std::vector<std::uint8_t>(count),
    };
    std::vector<float> swell(count);
    std::vector<float> sunk(count);
    std::vector<float> rough(count);
    const auto across = static_cast<float>(grid.across());

    for_rows(grid.across(), [&](std::int32_t first, std::int32_t last) {
        for (std::int32_t row = first; row < last; ++row) {
            for (std::int32_t column = 0; column < grid.across(); ++column) {
                const Index square = grid.at(column, row);
                const Spot spot =
                    spot_at(plates, settings.seed, (static_cast<float>(column) + 0.5F) / across,
                            (static_cast<float>(row) + 0.5F) / across);
                sketch.ground[square] = spot.crust;
                sketch.uplift[square] = spot.pushed;
                swell[square] = spot.swell;
                sunk[square] = spot.sunk;
                rough[square] = spot.rough;
                sketch.late[square] = spot.late;
                sketch.soft[square] = spot.soft;
                sketch.cover[square] = spot.cover;
                sketch.plate[square] = spot.plate;
            }
        }
    });

    // The sea comes up to wherever leaves the asked-for share of land.
    std::vector<float> sorted = sketch.ground;
    const auto shore = static_cast<std::size_t>(std::clamp(1.0F - settings.land, 0.0F, 1.0F) *
                                                static_cast<float>(count - 1));
    std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(shore),
                     sorted.end());
    const float line = sorted[shore];

    for (std::size_t square = 0; square < count; ++square) {
        const float over = sketch.ground[square] - line;
        // Low swells and dips, and a very little that differs from each
        // square to the next so that no two are quite level.
        sketch.ground[square] = starting_height(
            over, rough[square] + (0.05F * grid.chance(static_cast<Index>(square), 3)));
        const float rising =
            sketch.uplift[square] - sunk[square] + (over > 0 ? swell[square] : 0.0F);
        sketch.uplift[square] = rising * settings.uplift;
        sketch.late[square] = over > 0 ? sketch.late[square] : 0.0F;
    }
    return sketch;
}

} // namespace mapgen
