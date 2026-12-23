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

Colour mixed(Colour a, Colour b, float t) {
    return {
        .red = std::lerp(a.red, b.red, t),
        .green = std::lerp(a.green, b.green, t),
        .blue = std::lerp(a.blue, b.blue, t),
    };
}

Colour scaled(Colour colour, float by) {
    return {.red = colour.red * by, .green = colour.green * by, .blue = colour.blue * by};
}

// A picture being made, at twice the size it will be saved at so that lines
// come out smooth.
struct Canvas {
    std::int32_t across = 0;
    std::vector<Colour> pixels;

    explicit Canvas(const Frame& frame)
        : across(frame.pixels * 2),
          pixels(static_cast<std::size_t>(across) * static_cast<std::size_t>(across)) {}

    Colour& at(std::int32_t x, std::int32_t y) {
        return pixels[(static_cast<std::size_t>(y) * static_cast<std::size_t>(across)) +
                      static_cast<std::size_t>(x)];
    }
};

// Where things are in a picture.
struct View {
    const Grid* grid = nullptr;
    Frame frame;
    std::int32_t across = 0;

    // How many metres a pixel of the canvas is across.
    [[nodiscard]] double pixel() const {
        return frame.span / across;
    }

    // Where the middle of a pixel is, in squares of the grid east or south
    // of its north-west corner. It may be off the grid: the grid wraps.
    [[nodiscard]] float squares(std::int32_t pixel, double middle) const {
        const double metres =
            middle + ((static_cast<double>(pixel) + 0.5 - (across * 0.5)) * this->pixel());
        return static_cast<float>((metres + (kWorldMetres * 0.5)) / double{grid->square()});
    }
    // Where a place on the grid is in the picture, in pixels, taking
    // whichever way round the world is nearer the picture's middle.
    [[nodiscard]] float pixels(float squares, double middle) const {
        double metres = (double{squares} * double{grid->square()}) - (kWorldMetres * 0.5);
        metres -= middle;
        metres -= kWorldMetres * std::round(metres / kWorldMetres);
        return static_cast<float>((metres / pixel()) + (across * 0.5));
    }
};

// The square a place is in.
Index square_at(const Grid& grid, float east, float south) {
    return grid.at(static_cast<std::int32_t>(std::floor(east)),
                   static_cast<std::int32_t>(std::floor(south)));
}

// A value between the middles of the four squares nearest a place.
float between_squares(const Grid& grid, std::span<const float> values, float east, float south) {
    const float west_edge = std::floor(east - 0.5F);
    const float north_edge = std::floor(south - 0.5F);
    const auto column = static_cast<std::int32_t>(west_edge);
    const auto row = static_cast<std::int32_t>(north_edge);
    const float along = east - 0.5F - west_edge;
    const float down = south - 0.5F - north_edge;
    const float north =
        std::lerp(values[grid.at(column, row)], values[grid.at(column + 1, row)], along);
    const float further =
        std::lerp(values[grid.at(column, row + 1)], values[grid.at(column + 1, row + 1)], along);
    return std::lerp(north, further, down);
}

template <typename Shade> void fill(Canvas& canvas, Shade shade) {
    for_rows(canvas.across, [&](std::int32_t first, std::int32_t last) {
        for (std::int32_t y = first; y < last; ++y) {
            for (std::int32_t x = 0; x < canvas.across; ++x) {
                canvas.at(x, y) = shade(x, y);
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

Colour land_colour(float height) {
    for (std::size_t stop = 1; stop < kLand.size(); ++stop) {
        if (height < kLand.at(stop).height) {
            const Stop& low = kLand.at(stop - 1);
            const Stop& high = kLand.at(stop);
            return mixed(low.colour, high.colour,
                         (height - low.height) / (high.height - low.height));
        }
    }
    return kLand.back().colour;
}

// How bright a slope is, lit from the north-west. `east` and `south` are how
// much the ground rises that way over one pixel, in pixels.
float lit(float east, float south) {
    const float steep = std::sqrt(1.0F + (east * east) + (south * south));
    return std::clamp(0.35F + (0.65F * (0.75F + (0.55F * (east + south))) / steep), 0.35F, 1.3F);
}

// Draws a line of a given width, in pixels of the canvas.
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
                    canvas.at(px, py) = colour;
                }
            }
        }
    }
}

// Draws the rivers that are wide enough to see at the picture's size: those
// that drain a patch of land a dozen pixels across or more, and never less
// than a few squares of the grid, which is as fine as the grid can tell.
void draw_rivers(Canvas& canvas, const View& view, std::span<const float> ground,
                 const Flow& flow) {
    const Grid& grid = *view.grid;
    const float least = std::max(static_cast<float>(std::pow(view.pixel() * 24.0, 2.0)),
                                 grid.square() * grid.square() * 6.0F);
    for (Index square = 0; square < flow.to.size(); ++square) {
        const Index below = flow.to[square];
        const bool shown =
            flow.area[square] >= least && below != square && flow.level[square] <= ground[square];
        if (!shown) {
            continue;
        }
        const float x0 = view.pixels(grid.east(square), view.frame.east);
        const float y0 = view.pixels(grid.south(square), view.frame.south);
        // The other end is taken from this one the short way, so that a
        // river is not drawn the long way round the world.
        const float to_pixels = grid.square() / static_cast<float>(view.pixel());
        const auto half = static_cast<float>(grid.across()) * 0.5F;
        const auto short_way = [&](float squares) {
            return squares - (std::round(squares / (half * 2.0F)) * half * 2.0F);
        };
        const float x1 = x0 + (short_way(grid.east(below) - grid.east(square)) * to_pixels);
        const float y1 = y0 + (short_way(grid.south(below) - grid.south(square)) * to_pixels);
        const float width = 1.6F + (1.5F * std::log10(flow.area[square] / least));
        draw_line(canvas, x0, y0, x1, y1, std::min(width, 8.0F), kRiver);
    }
}

std::uint8_t to_byte(float value) {
    return static_cast<std::uint8_t>(std::clamp(value, 0.0F, 255.0F));
}

// Halves the canvas into the picture, each pixel the mean of four.
Picture finished(Canvas& canvas) {
    Picture picture = {.across = canvas.across / 2, .rgb = {}};
    picture.rgb.reserve(static_cast<std::size_t>(picture.across) *
                        static_cast<std::size_t>(picture.across) * 3);
    for (std::int32_t y = 0; y < picture.across; ++y) {
        for (std::int32_t x = 0; x < picture.across; ++x) {
            Colour sum;
            for (const auto& [dx, dy] :
                 std::array<std::array<std::int32_t, 2>, 4>{{{0, 0}, {1, 0}, {0, 1}, {1, 1}}}) {
                const Colour& part = canvas.at((x * 2) + dx, (y * 2) + dy);
                sum = {
                    .red = sum.red + part.red,
                    .green = sum.green + part.green,
                    .blue = sum.blue + part.blue,
                };
            }
            picture.rgb.insert(
                picture.rgb.end(),
                {to_byte(sum.red * 0.25F), to_byte(sum.green * 0.25F), to_byte(sum.blue * 0.25F)});
        }
    }
    return picture;
}

} // namespace

Picture relief(const Grid& grid, std::span<const float> ground, const Flow& flow,
               std::span<const float> rain, const Frame& frame) {
    Canvas canvas(frame);
    const View view = {.grid = &grid, .frame = frame, .across = canvas.across};
    // Slopes are far too gentle to see from this far up, so they are drawn
    // steeper: more so the more land a pixel covers.
    const auto steeper = static_cast<float>(4.0 + (view.pixel() / 1500.0));
    const auto pixel = static_cast<float>(view.pixel());
    const float step = pixel / grid.square();

    fill(canvas, [&](std::int32_t x, std::int32_t y) {
        const float east = view.squares(x, frame.east);
        const float south = view.squares(y, frame.south);
        const float height = between_squares(grid, ground, east, south);
        const float rise_east = (between_squares(grid, ground, east + step, south) -
                                 between_squares(grid, ground, east - step, south)) /
                                (2.0F * pixel);
        const float rise_south = (between_squares(grid, ground, east, south + step) -
                                  between_squares(grid, ground, east, south - step)) /
                                 (2.0F * pixel);
        const Index square = square_at(grid, east, south);
        if (flow.sea[square] != 0) {
            const float depth = std::clamp(-height / 3500.0F, 0.0F, 1.0F);
            return scaled(mixed(kShallows, kDeep, std::sqrt(depth)),
                          lit(rise_east * steeper * 0.3F, rise_south * steeper * 0.3F));
        }
        if (flow.level[square] > ground[square]) {
            return kLake;
        }
        const float dry = std::clamp((0.45F - rain[square]) / 0.3F, 0.0F, 1.0F);
        const Colour land = mixed(land_colour(std::max(height, 1.0F)),
                                  {.red = 214, .green = 190, .blue = 140}, 0.5F * dry);
        return scaled(land, lit(rise_east * steeper, rise_south * steeper));
    });
    draw_rivers(canvas, view, ground, flow);
    return finished(canvas);
}

Picture drainage(const Grid& grid, std::span<const float> ground, const Flow& flow,
                 const Frame& frame) {
    Canvas canvas(frame);
    const View view = {.grid = &grid, .frame = frame, .across = canvas.across};
    const float least = std::log10(grid.square() * grid.square());
    fill(canvas, [&](std::int32_t x, std::int32_t y) {
        const Index square =
            square_at(grid, view.squares(x, frame.east), view.squares(y, frame.south));
        if (flow.sea[square] != 0) {
            return Colour{.red = 16, .green = 24, .blue = 48};
        }
        // From one square's worth of land to a hundred thousand times that.
        const float much = std::clamp((std::log10(flow.area[square]) - least) / 5.0F, 0.0F, 1.0F);
        const Colour colour = mixed({.red = 44, .green = 40, .blue = 36},
                                    {.red = 150, .green = 225, .blue = 255}, much);
        return flow.level[square] > ground[square] ? mixed(colour, kLake, 0.6F) : colour;
    });
    return finished(canvas);
}

Picture sketched(const Grid& grid, const Sketch& sketch, const Frame& frame) {
    Canvas canvas(frame);
    const View view = {.grid = &grid, .frame = frame, .across = canvas.across};
    const float fastest = std::max(*std::ranges::max_element(sketch.uplift), 1.0e-9F);
    fill(canvas, [&](std::int32_t x, std::int32_t y) {
        const Index square =
            square_at(grid, view.squares(x, frame.east), view.squares(y, frame.south));
        // Each plate has a tint of its own; land is lighter than sea.
        const std::uint64_t tint = chance::scramble(sketch.plate[square]);
        const float shade = sketch.ground[square] > 0 ? 150.0F : 60.0F;
        const Colour plate = {
            .red = shade + static_cast<float>(tint & 31U),
            .green = shade + static_cast<float>((tint >> 8U) & 31U),
            .blue = shade + static_cast<float>((tint >> 16U) & 31U),
        };
        // Rising is red and sinking blue, the slow made plain to see.
        const float rate = sketch.uplift[square];
        if (rate < 0) {
            const float sinking = std::min(std::sqrt(-rate / fastest) * 2.0F, 1.0F);
            return mixed(plate, {.red = 30, .green = 60, .blue = 235}, sinking);
        }
        return mixed(plate, {.red = 235, .green = 40, .blue = 30}, std::sqrt(rate / fastest));
    });
    return finished(canvas);
}

Picture ground(const land::MapLand& land, const Frame& frame) {
    Canvas canvas(frame);
    const double pixel = frame.span / canvas.across;
    const auto block = std::max(static_cast<std::int32_t>(pixel / double{world::kCellSize}), 1);
    // How high the ground is at the middle of every pixel, and of a ring of
    // pixels round the picture, in metres.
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
    for_rows(wide, [&](std::int32_t first, std::int32_t last) {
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
            return mixed(kShallows, kDeep, std::clamp(-here / 3000.0F, 0.0F, 1.0F));
        }
        const float east = (height(x + 1, y) - height(x - 1, y)) * to_pixels;
        const float south = (height(x, y + 1) - height(x, y - 1)) * to_pixels;
        return scaled(land_colour(here), lit(east, south));
    });
    return finished(canvas);
}

Picture shaping(const Grid& grid, const land::Map& map, const Frame& frame) {
    Canvas canvas(frame);
    const View view = {.grid = &grid, .frame = frame, .across = canvas.across};
    fill(canvas, [&](std::int32_t x, std::int32_t y) {
        const Index square =
            square_at(grid, view.squares(x, frame.east), view.squares(y, frame.south));
        if (map.heights[square] <= 0) {
            return Colour{.red = 24, .green = 40, .blue = 72};
        }
        constexpr std::array<Colour, 3> kShaped = {
            Colour{.red = 120, .green = 200, .blue = 110},
            Colour{.red = 170, .green = 215, .blue = 255},
            Colour{.red = 235, .green = 205, .blue = 130},
        };
        const Colour colour = kShaped.at(static_cast<std::size_t>(map.shaped[square]));
        // Ridges of a kilometre and a half are as bright as it gets.
        const float ridges = std::min(static_cast<float>(map.relief[square]) / 150.0F, 1.0F);
        return scaled(colour, 0.3F + (0.7F * std::sqrt(ridges)));
    });
    return finished(canvas);
}

Picture rocks(const Grid& grid, const land::Map& map, const Frame& frame) {
    Canvas canvas(frame);
    const View view = {.grid = &grid, .frame = frame, .across = canvas.across};
    fill(canvas, [&](std::int32_t x, std::int32_t y) {
        const Index square =
            square_at(grid, view.squares(x, frame.east), view.squares(y, frame.south));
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
    return finished(canvas);
}

bool save(const Picture& picture, const char* path) {
    const auto across = static_cast<std::uint32_t>(picture.across);
    return image::save_png(across, across, picture.rgb, image::Layout::Rgb, path);
}

} // namespace mapgen
