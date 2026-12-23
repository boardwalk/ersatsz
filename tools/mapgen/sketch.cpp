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

// Lengths are shares of the way around the world, unless they say metres.
struct Plate {
    float u = 0;
    float v = 0;
    // Direction and speed, up to 1.
    float drift_u = 0;
    float drift_v = 0;
    // Above 0 is continent, and below is ocean floor.
    float crust = 0;
    // Distances to the plate are divided by this, so larger plates cover more.
    float size = 1;

    [[nodiscard]] bool is_continent() const {
        return crust > 0;
    }
};

float wrap(float apart) {
    return apart - std::round(apart);
}

float measure_distance(const Plate& a, const Plate& b) {
    return std::hypot(wrap(b.u - a.u), wrap(b.v - a.v));
}

// Each plate is the one of five random tries with the most room around it.
std::vector<Plate> drop_plates(const SketchSettings& settings) {
    // The extra step keeps the worlds of old seeds the same.
    chance::Stream random(chance::scramble(settings.seed) + chance::kStep);
    std::vector<Plate> plates;
    for (std::int32_t plate = 0; plate < settings.plates; ++plate) {
        Plate best;
        float best_room = -1;
        for (int attempt = 0; attempt < 5; ++attempt) {
            const Plate tried = {.u = random.choose_fraction(), .v = random.choose_fraction()};
            float room = 2;
            for (const Plate& other : plates) {
                room = std::min(room, measure_distance(tried, other) / other.size);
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
        // A few plates are very large. Those are mostly ocean, so that the land
        // is in several pieces.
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

// Falls smoothly from 1 at the peak to 0 at `width`.
float compute_hump(float from_peak, float width) {
    const float t = std::min(std::abs(from_peak) / width, 1.0F);
    return (1.0F - (t * t)) * (1.0F - (t * t));
}

struct Spot {
    // Above the sea level, which is chosen later, is land.
    float crust = 0;
    // Rising and sinking at the edges of plates, up to 1.
    float pushed = 0;
    float sunk = 0;
    // Rising away from the edges, for land only. Negative values sink.
    float swell = 0;
    // Metres of late lift.
    float late = 0;
    float soft = 1;
    // Unevenness of the starting ground, from 0 to 1.
    float rough = 0;
    float cover = 0;
    std::uint8_t plate = 0;
};

// The effect of two plates on a place near their edge.
struct Edge {
    float pushed = 0;
    float sunk = 0;
    float late = 0;
};

constexpr float kMetres = static_cast<float>(kWorldMetres);

// 1 between `from` and `to`, falling to 0 over `fade` on both sides.
float compute_band(float at, float from, float to, float fade) {
    return smooth(((at - from) / fade) + 1.0F) * smooth(((to - at) / fade) + 1.0F);
}

// For a place on `here`, `to_edge` metres from the edge. If both plates are of
// the same kind, the `first` rides over the other.
Edge compute_edge(const Plate& here, const Plate& there, bool first, float to_edge) {
    const float apart = measure_distance(here, there);
    const float towards_u = wrap(there.u - here.u) / apart;
    const float towards_v = wrap(there.v - here.v) / apart;
    // The speed of the collision. Few plates meet head on, so less than full
    // speed already counts as the most.
    const float closing = std::clamp((((here.drift_u - there.drift_u) * towards_u) +
                                      ((here.drift_v - there.drift_v) * towards_v)) *
                                         0.85F,
                                     -1.0F, 1.0F);
    constexpr float kKm = 1000.0F;
    if (closing < 0) {
        // A rift: a narrow valley between low shoulders.
        if (here.is_continent() && there.is_continent()) {
            return {
                .pushed = -closing * 0.06F * compute_hump(to_edge - (130 * kKm), 90 * kKm),
                .sunk = -closing * 0.12F * compute_hump(to_edge, 60 * kKm),
            };
        }
        return {};
    }
    if (here.is_continent() && there.is_continent()) {
        // On top: a range at the edge and high ground behind it.
        if (first) {
            return {
                .pushed = closing * compute_hump(to_edge, 450 * kKm),
                .late = closing * 5000.0F * compute_band(to_edge, 150 * kKm, 1000 * kKm, 300 * kKm),
            };
        }
        return {
            .pushed = closing * compute_hump(to_edge, 300 * kKm),
            .sunk = closing * 0.035F * compute_hump(to_edge - (480 * kKm), 220 * kKm),
        };
    }
    // Ocean floor under a continent: a range along the coast, and a trough
    // behind it.
    if (here.is_continent()) {
        return {
            .pushed = closing * 0.9F * compute_hump(to_edge - (250 * kKm), 250 * kKm),
            .sunk = closing * 0.025F * compute_hump(to_edge - (900 * kKm), 220 * kKm),
            .late = closing * 3500.0F * compute_band(to_edge, 300 * kKm, 700 * kKm, 200 * kKm),
        };
    }
    if (!there.is_continent() && first) {
        return {.pushed = closing * 0.7F * compute_hump(to_edge - (150 * kKm), 100 * kKm)};
    }
    return {};
}

Spot compute_spot(const std::vector<Plate>& plates, std::uint64_t seed, float u, float v) {
    // Bends the edges of the plates.
    constexpr float kBend = 0.06F;
    const float bent_u = u + (kBend * compute_layered_noise(u, v, 2, 8, seed + 100, 0.55F));
    const float bent_v = v + (kBend * compute_layered_noise(u, v, 2, 8, seed + 200, 0.55F));

    std::array<float, kMostPlates> away{};
    std::size_t nearest = 0;
    for (std::size_t plate = 0; plate < plates.size(); ++plate) {
        away[plate] = std::hypot(wrap(bent_u - plates[plate].u), wrap(bent_v - plates[plate].v)) /
                      plates[plate].size;
        if (away[plate] < away[nearest]) {
            nearest = plate;
        }
    }

    // Continents blend into ocean floor over about a thousand kilometres, where
    // noise in the crust draws the coast.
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
            // Accurate near the edge, where it matters.
            const float to_edge = further * here.size * plates[plate].size /
                                  (here.size + plates[plate].size) * kMetres;
            const Edge edge = compute_edge(here, plates[plate], nearest < plate, to_edge);
            pushed += edge.pushed;
            sunk += edge.sunk;
            late += edge.late;
        }
    }

    // Ranges vary in height, and islands form a broken line.
    const float along =
        std::clamp(0.55F + (1.1F * compute_layered_noise(u, v, 8, 4, seed + 300)), 0.05F, 1.3F);
    const float broken =
        here.is_continent()
            ? 1.0F
            : std::clamp((2.5F * compute_layered_noise(u, v, 32, 3, seed + 400)) - 0.1F, 0.0F,
                         1.0F);
    // Broad parts of a continent rise or sink slowly.
    const float province = compute_layered_noise(u, v, 4, 3, seed + 600);
    const float rising = 0.12F * smooth((province - 0.05F) / 0.4F);
    // Areas with late lift have ragged edges and different heights.
    const float ragged = province + (0.1F * compute_layered_noise(u, v, 32, 4, seed + 1000));
    const float lifted =
        smooth((ragged - 0.12F) / 0.1F) *
        (800.0F +
         (1700.0F * std::clamp(0.5F + compute_layered_noise(u, v, 2, 2, seed + 1100), 0.0F, 1.0F)));
    // High ground behind a range comes and goes.
    const float behind = std::clamp((2.0F * along) - 0.2F, 0.0F, 1.0F);
    const float sinking = 0.013F * smooth((-province - 0.25F) / 0.25F);
    const float deep =
        std::clamp(0.5F + (1.5F * compute_layered_noise(u, v, 16, 3, seed + 900)), 0.0F, 1.5F);
    // Old, worn ranges that still rise a little.
    const float line = 1.0F - std::abs(compute_layered_noise(u, v, 8, 3, seed + 700));
    const float old = std::clamp(0.3F + compute_layered_noise(u, v, 2, 3, seed + 800), 0.0F, 1.0F) *
                      line * line * line * line;
    return {
        .crust = (crust / weight) + (1.1F * compute_layered_noise(u, v, 4, 8, seed + 500, 0.6F)),
        .pushed = std::min(pushed, 1.0F) * along * broken,
        .sunk = sunk * deep,
        .swell = 0.03F + rising - sinking + (0.2F * old),
        .late = std::max(lifted, late * behind),
        // Varies between regions, and in bands within them.
        .soft = std::exp((1.1F * compute_layered_noise(u, v, 16, 2, seed + 1200)) +
                         (0.9F * compute_layered_noise(u, v, 128, 3, seed + 1300))),
        .rough = std::clamp(0.5F + compute_layered_noise(u, v, 256, 3, seed + 1400), 0.0F, 1.0F),
        // About a third of the world has no beds.
        .cover = 5000.0F *
                 std::max(0.3F + (1.2F * compute_layered_noise(u, v, 4, 3, seed + 1500)), 0.0F),
        .plate = static_cast<std::uint8_t>(nearest),
    };
}

// `over` is the crust above the line between land and sea.
float compute_start_height(float over, float roughness) {
    if (over > 0) {
        return 5.0F + (250.0F * std::min(over, 1.5F)) + (20.0F * roughness);
    }
    // A shallow shelf, then the deep sea.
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
    const auto across = static_cast<float>(grid.get_size());

    run_for_rows(grid.get_size(), [&](std::int32_t first, std::int32_t last) {
        for (std::int32_t row = first; row < last; ++row) {
            for (std::int32_t column = 0; column < grid.get_size(); ++column) {
                const Index square = grid.get_square(column, row);
                const Spot spot = compute_spot(plates, settings.seed,
                                               (static_cast<float>(column) + 0.5F) / across,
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

    // Puts the sea where it leaves the wanted share of land.
    std::vector<float> sorted = sketch.ground;
    const auto shore = static_cast<std::size_t>(std::clamp(1.0F - settings.land, 0.0F, 1.0F) *
                                                static_cast<float>(count - 1));
    std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(shore),
                     sorted.end());
    const float line = sorted[shore];

    for (std::size_t square = 0; square < count; ++square) {
        const float over = sketch.ground[square] - line;
        // Neighbours differ a little, so that no two are level.
        sketch.ground[square] = compute_start_height(
            over, rough[square] + (0.05F * grid.choose_fraction(static_cast<Index>(square), 3)));
        const float rising =
            sketch.uplift[square] - sunk[square] + (over > 0 ? swell[square] : 0.0F);
        sketch.uplift[square] = rising * settings.uplift;
        sketch.late[square] = over > 0 ? sketch.late[square] : 0.0F;
    }
    return sketch;
}

} // namespace mapgen
