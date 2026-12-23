#include "picture.h"

#include "chance/chance.h"
#include "image/png.h"
#include "land/beds.h"
#include "rows.h"
#include "world/pieces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace mapgen {

namespace {

struct Colour {
    float red = 0;
    float green = 0;
    float blue = 0;
};

Colour mix(Colour a, Colour b, float t) {
    return {
        .red = std::lerp(a.red, b.red, t),
        .green = std::lerp(a.green, b.green, t),
        .blue = std::lerp(a.blue, b.blue, t),
    };
}

Colour multiply(Colour colour, float by) {
    return {.red = colour.red * by, .green = colour.green * by, .blue = colour.blue * by};
}

// Twice the size of the picture, so that lines come out smooth.
struct Canvas {
    std::int32_t across = 0;
    std::vector<Colour> pixels;

    explicit Canvas(const Frame& frame)
        : across(frame.pixels * 2),
          pixels(static_cast<std::size_t>(across) * static_cast<std::size_t>(across)) {}

    Colour& get_pixel(std::int32_t x, std::int32_t y) {
        return pixels[(static_cast<std::size_t>(y) * static_cast<std::size_t>(across)) +
                      static_cast<std::size_t>(x)];
    }
};

struct View {
    const Grid* grid = nullptr;
    Frame frame;
    std::int32_t across = 0;

    // In metres.
    [[nodiscard]] double get_pixel_size() const {
        return frame.span / across;
    }

    // From pixels to squares from the grid's north-west corner. The result may
    // be off the grid, which wraps.
    [[nodiscard]] float convert_to_squares(std::int32_t pixel, double middle) const {
        const double metres =
            middle + ((static_cast<double>(pixel) + 0.5 - (across * 0.5)) * this->get_pixel_size());
        return static_cast<float>((metres + (kWorldMetres * 0.5)) /
                                  double{grid->get_square_size()});
    }
    // From squares to pixels, the short way round the world.
    [[nodiscard]] float convert_to_pixels(float squares, double middle) const {
        double metres = (double{squares} * double{grid->get_square_size()}) - (kWorldMetres * 0.5);
        metres -= middle;
        metres -= kWorldMetres * std::round(metres / kWorldMetres);
        return static_cast<float>((metres / get_pixel_size()) + (across * 0.5));
    }
};

Index get_square(const Grid& grid, float east, float south) {
    return grid.get_square(static_cast<std::int32_t>(std::floor(east)),
                           static_cast<std::int32_t>(std::floor(south)));
}

// Blends the four squares around a place.
float interpolate(const Grid& grid, std::span<const float> values, float east, float south) {
    const float west_edge = std::floor(east - 0.5F);
    const float north_edge = std::floor(south - 0.5F);
    const auto column = static_cast<std::int32_t>(west_edge);
    const auto row = static_cast<std::int32_t>(north_edge);
    const float along = east - 0.5F - west_edge;
    const float down = south - 0.5F - north_edge;
    const float north = std::lerp(values[grid.get_square(column, row)],
                                  values[grid.get_square(column + 1, row)], along);
    const float further = std::lerp(values[grid.get_square(column, row + 1)],
                                    values[grid.get_square(column + 1, row + 1)], along);
    return std::lerp(north, further, down);
}

template <typename Shade> void fill(Canvas& canvas, Shade shade) {
    run_for_rows(canvas.across, [&](std::int32_t first, std::int32_t last) {
        for (std::int32_t y = first; y < last; ++y) {
            for (std::int32_t x = 0; x < canvas.across; ++x) {
                canvas.get_pixel(x, y) = shade(x, y);
            }
        }
    });
}

struct Stop {
    float height = 0;
    Colour colour;
};
constexpr std::array<Stop, 7> kLand = {
    Stop{.height = 0, .colour = {.red = 96, .green = 142, .blue = 88}},
    Stop{.height = 300, .colour = {.red = 138, .green = 168, .blue = 104}},
    Stop{.height = 900, .colour = {.red = 190, .green = 186, .blue = 128}},
    Stop{.height = 1800, .colour = {.red = 168, .green = 136, .blue = 98}},
    Stop{.height = 3000, .colour = {.red = 142, .green = 122, .blue = 110}},
    Stop{.height = 4200, .colour = {.red = 190, .green = 188, .blue = 186}},
    Stop{.height = 5500, .colour = {.red = 250, .green = 250, .blue = 250}},
};
constexpr Colour kShallows = {.red = 132, .green = 178, .blue = 214};
constexpr Colour kDeep = {.red = 28, .green = 52, .blue = 112};
constexpr Colour kLake = {.red = 74, .green = 128, .blue = 196};
constexpr Colour kRiver = {.red = 36, .green = 84, .blue = 170};

Colour get_land_colour(float height) {
    for (std::size_t stop = 1; stop < kLand.size(); ++stop) {
        if (height < kLand.at(stop).height) {
            const Stop& low = kLand.at(stop - 1);
            const Stop& high = kLand.at(stop);
            return mix(low.colour, high.colour, (height - low.height) / (high.height - low.height));
        }
    }
    return kLand.back().colour;
}

// Lit from the north-west. The arguments are the slopes to the east and south.
float compute_shading(float east, float south) {
    const float steep = std::sqrt(1.0F + (east * east) + (south * south));
    return std::clamp(0.35F + (0.65F * (0.75F + (0.55F * (east + south))) / steep), 0.35F, 1.3F);
}

void draw_line(Canvas& canvas, float x0, float y0, float x1, float y1, float width, Colour colour) {
    const float reach = width * 0.5F;
    const float length = std::hypot(x1 - x0, y1 - y0);
    const auto dabs = static_cast<std::int32_t>(std::ceil(length * 2.0F)) + 1;
    const auto limit = static_cast<float>(canvas.across);
    for (std::int32_t dab = 0; dab < dabs; ++dab) {
        const float along = static_cast<float>(dab) / static_cast<float>(std::max(dabs - 1, 1));
        const float x = std::lerp(x0, x1, along);
        const float y = std::lerp(y0, y1, along);
        if (x < -reach || y < -reach || x >= limit + reach || y >= limit + reach) {
            continue;
        }
        const auto left = std::max(static_cast<std::int32_t>(std::floor(x - reach)), 0);
        const auto right =
            std::min(static_cast<std::int32_t>(std::ceil(x + reach)), canvas.across - 1);
        const auto top = std::max(static_cast<std::int32_t>(std::floor(y - reach)), 0);
        const auto bottom =
            std::min(static_cast<std::int32_t>(std::ceil(y + reach)), canvas.across - 1);
        for (std::int32_t py = top; py <= bottom; ++py) {
            for (std::int32_t px = left; px <= right; ++px) {
                const float away = std::hypot(static_cast<float>(px) + 0.5F - x,
                                              static_cast<float>(py) + 0.5F - y);
                if (away <= std::max(reach, 0.71F)) {
                    canvas.get_pixel(px, py) = colour;
                }
            }
        }
    }
}

// Draws rivers that drain at least about a dozen pixels, and six squares.
void draw_rivers(Canvas& canvas, const View& view, std::span<const float> ground,
                 const Flow& flow) {
    const Grid& grid = *view.grid;
    const float least = std::max(static_cast<float>(std::pow(view.get_pixel_size() * 24.0, 2.0)),
                                 grid.get_square_size() * grid.get_square_size() * 6.0F);
    for (Index square = 0; square < flow.to.size(); ++square) {
        const Index below = flow.to[square];
        const bool shown =
            flow.area[square] >= least && below != square && flow.level[square] <= ground[square];
        if (!shown) {
            continue;
        }
        const float x0 = view.convert_to_pixels(grid.get_east(square), view.frame.east);
        const float y0 = view.convert_to_pixels(grid.get_south(square), view.frame.south);
        // Drawn from the first end, so that no river goes the long way round
        // the world.
        const float to_pixels = grid.get_square_size() / static_cast<float>(view.get_pixel_size());
        const auto half = static_cast<float>(grid.get_size()) * 0.5F;
        const auto wrap = [&](float squares) {
            return squares - (std::round(squares / (half * 2.0F)) * half * 2.0F);
        };
        const float x1 = x0 + (wrap(grid.get_east(below) - grid.get_east(square)) * to_pixels);
        const float y1 = y0 + (wrap(grid.get_south(below) - grid.get_south(square)) * to_pixels);
        const float width = 1.6F + (1.5F * std::log10(flow.area[square] / least));
        draw_line(canvas, x0, y0, x1, y1, std::min(width, 8.0F), kRiver);
    }
}

std::uint8_t convert_to_byte(float value) {
    return static_cast<std::uint8_t>(std::clamp(value, 0.0F, 255.0F));
}

// Halves the canvas.
Picture make_picture(Canvas& canvas) {
    Picture picture = {.across = canvas.across / 2, .rgb = {}};
    picture.rgb.reserve(static_cast<std::size_t>(picture.across) *
                        static_cast<std::size_t>(picture.across) * 3);
    for (std::int32_t y = 0; y < picture.across; ++y) {
        for (std::int32_t x = 0; x < picture.across; ++x) {
            Colour sum;
            for (const auto& [dx, dy] :
                 std::array<std::array<std::int32_t, 2>, 4>{{{0, 0}, {1, 0}, {0, 1}, {1, 1}}}) {
                const Colour& part = canvas.get_pixel((x * 2) + dx, (y * 2) + dy);
                sum = {
                    .red = sum.red + part.red,
                    .green = sum.green + part.green,
                    .blue = sum.blue + part.blue,
                };
            }
            picture.rgb.insert(picture.rgb.end(), {
                                                      convert_to_byte(sum.red * 0.25F),
                                                      convert_to_byte(sum.green * 0.25F),
                                                      convert_to_byte(sum.blue * 0.25F),
                                                  });
        }
    }
    return picture;
}

} // namespace

Picture draw_relief(const Grid& grid, std::span<const float> ground, const Flow& flow,
                    std::span<const float> rain, const Frame& frame) {
    Canvas canvas(frame);
    const View view = {.grid = &grid, .frame = frame, .across = canvas.across};
    // Slopes are too gentle to see from this far, so they are exaggerated.
    const auto steeper = static_cast<float>(4.0 + (view.get_pixel_size() / 1500.0));
    const auto pixel = static_cast<float>(view.get_pixel_size());
    const float step = pixel / grid.get_square_size();

    fill(canvas, [&](std::int32_t x, std::int32_t y) {
        const float east = view.convert_to_squares(x, frame.east);
        const float south = view.convert_to_squares(y, frame.south);
        const float height = interpolate(grid, ground, east, south);
        const float rise_east = (interpolate(grid, ground, east + step, south) -
                                 interpolate(grid, ground, east - step, south)) /
                                (2.0F * pixel);
        const float rise_south = (interpolate(grid, ground, east, south + step) -
                                  interpolate(grid, ground, east, south - step)) /
                                 (2.0F * pixel);
        const Index square = get_square(grid, east, south);
        if (flow.sea[square] != 0) {
            const float depth = std::clamp(-height / 3500.0F, 0.0F, 1.0F);
            return multiply(
                mix(kShallows, kDeep, std::sqrt(depth)),
                compute_shading(rise_east * steeper * 0.3F, rise_south * steeper * 0.3F));
        }
        if (flow.level[square] > ground[square]) {
            return kLake;
        }
        const float dry = std::clamp((0.45F - rain[square]) / 0.3F, 0.0F, 1.0F);
        const Colour land = mix(get_land_colour(std::max(height, 1.0F)),
                                {.red = 214, .green = 190, .blue = 140}, 0.5F * dry);
        return multiply(land, compute_shading(rise_east * steeper, rise_south * steeper));
    });
    draw_rivers(canvas, view, ground, flow);
    return make_picture(canvas);
}

Picture draw_drainage(const Grid& grid, std::span<const float> ground, const Flow& flow,
                      const Frame& frame) {
    Canvas canvas(frame);
    const View view = {.grid = &grid, .frame = frame, .across = canvas.across};
    const float least = std::log10(grid.get_square_size() * grid.get_square_size());
    fill(canvas, [&](std::int32_t x, std::int32_t y) {
        const Index square = get_square(grid, view.convert_to_squares(x, frame.east),
                                        view.convert_to_squares(y, frame.south));
        if (flow.sea[square] != 0) {
            return Colour{.red = 16, .green = 24, .blue = 48};
        }
        // From one square to a hundred thousand.
        const float much = std::clamp((std::log10(flow.area[square]) - least) / 5.0F, 0.0F, 1.0F);
        const Colour colour = mix({.red = 44, .green = 40, .blue = 36},
                                  {.red = 150, .green = 225, .blue = 255}, much);
        return flow.level[square] > ground[square] ? mix(colour, kLake, 0.6F) : colour;
    });
    return make_picture(canvas);
}

Picture draw_sketch(const Grid& grid, const Sketch& sketch, const Frame& frame) {
    Canvas canvas(frame);
    const View view = {.grid = &grid, .frame = frame, .across = canvas.across};
    const float fastest = std::max(*std::ranges::max_element(sketch.uplift), 1.0e-9F);
    fill(canvas, [&](std::int32_t x, std::int32_t y) {
        const Index square = get_square(grid, view.convert_to_squares(x, frame.east),
                                        view.convert_to_squares(y, frame.south));
        // A colour for each plate.
        const std::uint64_t tint = chance::scramble(sketch.plate[square]);
        const float shade = sketch.ground[square] > 0 ? 150.0F : 60.0F;
        const Colour plate = {
            .red = shade + static_cast<float>(tint & 31U),
            .green = shade + static_cast<float>((tint >> 8U) & 31U),
            .blue = shade + static_cast<float>((tint >> 16U) & 31U),
        };
        // The square root makes slow changes visible.
        const float rate = sketch.uplift[square];
        if (rate < 0) {
            const float sinking = std::min(std::sqrt(-rate / fastest) * 2.0F, 1.0F);
            return mix(plate, {.red = 30, .green = 60, .blue = 235}, sinking);
        }
        return mix(plate, {.red = 235, .green = 40, .blue = 30}, std::sqrt(rate / fastest));
    });
    return make_picture(canvas);
}

Picture draw_ground(const land::MapLand& land, const Frame& frame) {
    Canvas canvas(frame);
    const double pixel = frame.span / canvas.across;
    const auto block = std::max(static_cast<std::int32_t>(pixel / double{world::kCellSize}), 1);
    // Heights at each pixel, with a border of one pixel for the slopes.
    const std::int32_t wide = canvas.across + 2;
    std::vector<float> heights(static_cast<std::size_t>(wide) * static_cast<std::size_t>(wide));
    const auto height = [&](std::int32_t x, std::int32_t y) -> float& {
        return heights[(static_cast<std::size_t>(y + 1) * static_cast<std::size_t>(wide)) +
                       static_cast<std::size_t>(x + 1)];
    };
    const auto cells = [&](std::int32_t at, double middle) {
        const double metres =
            middle + ((static_cast<double>(at) + 0.5 - (canvas.across * 0.5)) * pixel);
        return static_cast<std::int32_t>(std::llround(metres / double{world::kCellSize}));
    };
    run_for_rows(wide, [&](std::int32_t first, std::int32_t last) {
        for (std::int32_t y = first - 1; y < last - 1; ++y) {
            for (std::int32_t x = -1; x <= canvas.across; ++x) {
                height(x, y) = static_cast<float>(land.get_height(cells(x, frame.east),
                                                                  cells(y, frame.south), block)) /
                               static_cast<float>(world::kStepsPerMetre);
            }
        }
    });
    const auto to_pixels = static_cast<float>(0.5 / pixel);
    fill(canvas, [&](std::int32_t x, std::int32_t y) {
        const float here = height(x, y);
        if (here <= 0) {
            return mix(kShallows, kDeep, std::clamp(-here / 3000.0F, 0.0F, 1.0F));
        }
        const float east = (height(x + 1, y) - height(x - 1, y)) * to_pixels;
        const float south = (height(x, y + 1) - height(x, y - 1)) * to_pixels;
        return multiply(get_land_colour(here), compute_shading(east, south));
    });
    return make_picture(canvas);
}

Picture draw_shaping(const Grid& grid, const land::Map& map, const Frame& frame) {
    Canvas canvas(frame);
    const View view = {.grid = &grid, .frame = frame, .across = canvas.across};
    fill(canvas, [&](std::int32_t x, std::int32_t y) {
        const Index square = get_square(grid, view.convert_to_squares(x, frame.east),
                                        view.convert_to_squares(y, frame.south));
        if (map.heights[square] <= 0) {
            return Colour{.red = 24, .green = 40, .blue = 72};
        }
        constexpr std::array<Colour, 3> kShaped = {
            Colour{.red = 120, .green = 200, .blue = 110},
            Colour{.red = 170, .green = 215, .blue = 255},
            Colour{.red = 235, .green = 205, .blue = 130},
        };
        const Colour colour = kShaped.at(static_cast<std::size_t>(map.shaped[square]));
        // Brightest at 1500 m.
        const float ridges = std::min(static_cast<float>(map.relief[square]) / 150.0F, 1.0F);
        return multiply(colour, 0.3F + (0.7F * std::sqrt(ridges)));
    });
    return make_picture(canvas);
}

Picture draw_rocks(const Grid& grid, const land::Map& map, const Frame& frame) {
    Canvas canvas(frame);
    const View view = {.grid = &grid, .frame = frame, .across = canvas.across};
    fill(canvas, [&](std::int32_t x, std::int32_t y) {
        const Index square = get_square(grid, view.convert_to_squares(x, frame.east),
                                        view.convert_to_squares(y, frame.south));
        if (map.heights[square] <= 0) {
            return Colour{.red = 24, .green = 40, .blue = 72};
        }
        if (map.sediment[square] >= 10) {
            return Colour{.red = 238, .green = 214, .blue = 120};
        }
        const std::int64_t bed = std::int64_t{map.heights[square]} - map.raised[square];
        if (bed < std::int64_t{map.cover[square]} * -50) {
            return Colour{.red = 150, .green = 150, .blue = 160};
        }
        const std::int64_t height = (bed * land::kBedMetre * 65536) / map.bed_scale;
        return land::is_hard_rock(land::kGreatBeds, map.seed, height)
                   ? Colour{.red = 110, .green = 60, .blue = 40}
                   : Colour{.red = 205, .green = 170, .blue = 125};
    });
    return make_picture(canvas);
}

bool save(const Picture& picture, const char* path) {
    const auto across = static_cast<std::uint32_t>(picture.across);
    return image::save_png(across, across, picture.rgb, image::Layout::Rgb, path);
}

} // namespace mapgen
