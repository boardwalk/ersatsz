// Makes the map of the world, and pictures of it to look at.
//
// From a seed it sketches where the land and the sea are and how fast the
// land rises, lets rivers wear the land down for some millions of years, and
// writes what is left: the map the game will make its land from, and
// pictures of the whole world and of any parts asked for.

#include "mapgen/chart.h"
#include "mapgen/erode.h"
#include "mapgen/flow.h"
#include "mapgen/grid.h"
#include "mapgen/ice.h"
#include "mapgen/picture.h"
#include "mapgen/rain.h"
#include "mapgen/sketch.h"
#include "world/map.h"
#include "world/map_land.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using mapgen::Index;

struct Options {
    mapgen::SketchSettings sketch;
    mapgen::ErodeSettings erode;
    mapgen::IceSettings ice;
    // How many squares the grid has each way.
    std::int32_t across = 1024;
    // A river is put on the map from where this many square kilometres of
    // land drain through it, if a metre of rain a year falls on it: more
    // land where it is drier.
    float rivers = 5000.0F;
    // How high the ridges inside a square stand, against how far the squares
    // round it stand above or below it.
    float relief = 3.0F;
    // Ground with this many metres of what water laid down lying on its
    // rock is what was laid down.
    float laid = 10.0F;
    // How many pixels across the pictures are.
    std::int32_t pixels = 2048;
    std::string out = "build/map";
    // A map to look at, in place of making one.
    std::string look;
    // Parts of the world to draw besides the whole.
    std::vector<mapgen::Frame> closer;
};

const char* const kUsage =
    "usage: ersatsz-mapgen [options]\n"
    "  --seed N          which world to make (1)\n"
    "  --across N        squares in the grid each way, a power of two (1024)\n"
    "  --plates N        plates in the crust, up to 64 (40)\n"
    "  --land F          how much of the world is land in the end (0.29)\n"
    "  --uplift F        fastest rise of the land, metres a year (0.0004)\n"
    "  --steps N         steps of wearing (150)\n"
    "  --years F         years in a step (200000)\n"
    "  --late N          how many of the last steps the late lift takes (30)\n"
    "  --wear F          how easily rivers cut (1e-6)\n"
    "  --high F          a hundredth of the land is higher than this, metres (4000)\n"
    "  --icewear F       how hard ice wears ground above the snow line (1.2e-7)\n"
    "  --settle F        how readily rivers drop what they carry (1)\n"
    "  --passes N        times a step goes over the land to settle it (2)\n"
    "  --silt F          how fast still water fills a lake, metres a year (1e-5)\n"
    "  --dig F           how deep the ice dug along valleys, metres (300)\n"
    "  --scour F         how deep it scoured between them, metres (45)\n"
    "  --sag F           how far the ground still sags under it, metres (60)\n"
    "  --puddle F        water shallower than this is not a lake, metres (5)\n"
    "  --rivers F        least land a mapped river drains, square km with\n"
    "                    a metre of rain a year (5000)\n"
    "  --relief F        how high the ridges in a square stand, against how\n"
    "                    far the squares round it stand above or below (3)\n"
    "  --laid F          least depth laid on the rock for ground to count as laid\n"
    "                    down, metres (10)\n"
    "  --pixels N        size of the pictures (2048)\n"
    "  --closer E,S,W    also draw the part W km across whose middle is E km\n"
    "                    east and S km south of the middle of the world\n"
    "  --out DIR         where to write (build/map)\n"
    "  --look FILE       make no map: draw the ground the game makes from\n"
    "                    this one, for each part given with --closer\n";

std::optional<mapgen::Frame> parse_frame(const char* text) {
    // Three numbers with commas between.
    std::array<double, 3> numbers{};
    for (double& number : numbers) {
        char* end = nullptr;
        number = std::strtod(text, &end);
        const bool last = &number == &numbers.back();
        if (end == text || *end != (last ? '\0' : ',')) {
            return std::nullopt;
        }
        text = last ? end : std::next(end);
    }
    if (numbers[2] <= 0) {
        return std::nullopt;
    }
    return mapgen::Frame{
        .east = numbers[0] * 1000.0,
        .south = numbers[1] * 1000.0,
        .span = numbers[2] * 1000.0,
    };
}

// Takes one of the options about what the map says of its squares, or the
// map to look at. False if it is not one of those.
bool take_charting(Options& options, std::string_view name, const char* value) {
    if (name == "--relief") {
        options.relief = std::strtof(value, nullptr);
    } else if (name == "--laid") {
        options.laid = std::strtof(value, nullptr);
    } else if (name == "--look") {
        options.look = value;
    } else {
        return false;
    }
    return true;
}

// Takes one option and its value. False if it is not known.
bool take(Options& options, std::string_view name, const char* value) {
    const auto whole = [&] { return static_cast<std::int32_t>(std::strtol(value, nullptr, 10)); };
    const auto real = [&] { return std::strtof(value, nullptr); };
    if (name == "--seed") {
        options.sketch.seed = std::strtoull(value, nullptr, 10);
    } else if (name == "--across") {
        options.across = whole();
    } else if (name == "--plates") {
        options.sketch.plates = whole();
    } else if (name == "--land") {
        options.ice.land = real();
        // The sea rises at the end, so there is more land to begin with.
        options.sketch.land = options.ice.land * 1.035F;
    } else if (name == "--dig") {
        options.ice.dig = real();
    } else if (name == "--scour") {
        options.ice.scour = real();
    } else if (name == "--sag") {
        options.ice.sag = real();
    } else if (name == "--uplift") {
        options.sketch.uplift = real();
    } else if (name == "--steps") {
        options.erode.steps = whole();
    } else if (name == "--late") {
        options.erode.late = whole();
    } else if (name == "--years") {
        options.erode.years = real();
    } else if (name == "--wear") {
        options.erode.wear = real();
    } else if (name == "--high") {
        options.erode.high = real();
    } else if (name == "--icewear") {
        options.erode.ice = real();
    } else if (name == "--passes") {
        options.erode.passes = whole();
    } else if (name == "--settle") {
        options.erode.settle = real();
    } else if (name == "--silt") {
        options.erode.silt = real();
    } else if (name == "--puddle") {
        options.erode.puddle = real();
    } else if (name == "--rivers") {
        options.rivers = real();
    } else if (name == "--pixels") {
        options.pixels = whole();
    } else if (name == "--out") {
        options.out = value;
    } else if (name == "--closer") {
        const std::optional<mapgen::Frame> frame = parse_frame(value);
        if (!frame) {
            return false;
        }
        options.closer.push_back(*frame);
    } else {
        return take_charting(options, name, value);
    }
    return true;
}

bool sensible(const Options& options) {
    return options.across >= 16 && options.across <= 16384 &&
           std::has_single_bit(static_cast<std::uint32_t>(options.across)) &&
           options.sketch.plates >= 2 && options.sketch.plates <= mapgen::kMostPlates &&
           options.sketch.land > 0 && options.sketch.land < 1 && options.erode.steps >= 1 &&
           options.erode.years > 0 && options.erode.high > 0 && options.pixels >= 16 &&
           options.pixels <= 8192;
}

std::optional<Options> parse(int argc, char** argv) {
    Options options;
    for (int arg = 1; arg < argc; arg += 2) {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        const char* value = arg + 1 < argc ? argv[arg + 1] : nullptr;
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        if (value == nullptr || !take(options, argv[arg], value)) {
            return std::nullopt;
        }
    }
    if (!sensible(options)) {
        return std::nullopt;
    }
    return options;
}

double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

// A line about how the land stands.
void report(int step, std::span<const float> ground, const mapgen::Flow& flow, double seconds) {
    std::size_t land = 0;
    std::size_t lake = 0;
    double sum = 0;
    float highest = 0;
    for (std::size_t square = 0; square < ground.size(); ++square) {
        if (flow.sea[square] == 0) {
            land += 1;
            sum += double{ground[square]};
            highest = std::max(highest, ground[square]);
            lake += flow.level[square] > ground[square] ? 1 : 0;
        }
    }
    const auto squares = static_cast<double>(ground.size());
    const auto land_squares = static_cast<double>(std::max<std::size_t>(land, 1));
    std::printf("step %3d: land %4.1f%%, highest %5.0f m, mean %4.0f m, hollows %7zu, "
                "under lakes %4.1f%% of land, %5.1f s\n",
                step, 100.0 * static_cast<double>(land) / squares, double{highest},
                sum / land_squares, flow.bottoms.size() - 1,
                100.0 * static_cast<double>(lake) / land_squares, seconds);
    std::fflush(stdout);
}

// A line about what shaped the land and how much it rises and falls.
void report_shapes(const world::Map& map) {
    std::array<std::size_t, 3> shaped{};
    std::vector<int> reliefs;
    for (std::size_t square = 0; square < map.heights.size(); ++square) {
        if (map.heights[square] > 0) {
            shaped.at(static_cast<std::size_t>(map.shaped[square])) += 1;
            reliefs.push_back(map.relief[square] * 10);
        }
    }
    if (reliefs.empty()) {
        return;
    }
    std::ranges::sort(reliefs);
    const auto land = static_cast<double>(reliefs.size());
    const auto share = [&](world::Map::Shaped by) {
        return 100.0 * static_cast<double>(shaped.at(static_cast<std::size_t>(by))) / land;
    };
    const auto ridges = [&](std::size_t part) {
        return reliefs[(reliefs.size() - 1) * part / 100];
    };
    std::printf("shaped by water %.0f%%, by ice %.0f%%, laid down %.0f%% of land; ridges stand "
                "%d m over the water at the middle square, %d m at nine in ten, %d m at most\n",
                share(world::Map::Shaped::Water), share(world::Map::Shaped::Ice),
                share(world::Map::Shaped::Laid), ridges(50), ridges(90), ridges(100));
}

bool write_pictures(const Options& options, const mapgen::Grid& grid, const mapgen::Sketch& sketch,
                    std::span<const float> ground, const mapgen::Flow& flow,
                    std::span<const float> rain) {
    const auto path = [&](const std::string& name) { return options.out + "/" + name + ".png"; };
    const mapgen::Frame whole = {.pixels = options.pixels};
    bool saved =
        mapgen::save(mapgen::sketched(grid, sketch, whole), path("sketch").c_str()) &&
        mapgen::save(mapgen::relief(grid, ground, flow, rain, whole), path("relief").c_str()) &&
        mapgen::save(mapgen::drainage(grid, ground, flow, whole), path("drainage").c_str());
    for (std::size_t part = 0; part < options.closer.size(); ++part) {
        mapgen::Frame frame = options.closer[part];
        frame.pixels = options.pixels;
        const std::string name = "closer-" + std::to_string(part + 1);
        saved = saved &&
                mapgen::save(mapgen::relief(grid, ground, flow, rain, frame), path(name).c_str());
    }
    return saved;
}

// Writes the map, reads it back, and says what is wrong with it if anything
// is.
bool write_map(const Options& options, const world::Map& map) {
    const std::string path = options.out + "/world.map";
    if (!world::save_map(map, path.c_str())) {
        std::fprintf(stderr, "ersatsz-mapgen: could not write %s\n", path.c_str());
        return false;
    }
    const std::optional<world::Map> back = world::load_map(path.c_str());
    if (!back || !(*back == map)) {
        std::fprintf(stderr, "ersatsz-mapgen: %s does not read back as it was written\n",
                     path.c_str());
        return false;
    }
    const std::vector<std::string> faults = world::map_faults(*back);
    for (const std::string& fault : faults) {
        std::fprintf(stderr, "ersatsz-mapgen: the map is wrong: %s\n", fault.c_str());
    }
    std::printf("map: %zu river nodes, %zu lakes, %s\n", map.rivers.size(), map.lakes.size(),
                faults.empty() ? "sound" : "WRONG");
    return faults.empty();
}

// Draws the ground the game makes from a map that is already made.
int look(const Options& options) {
    std::optional<world::Map> map = world::load_map(options.look.c_str());
    if (!map || !world::makes_land(*map)) {
        std::fprintf(stderr, "ersatsz-mapgen: %s is not a map that land is made from\n",
                     options.look.c_str());
        return 1;
    }
    const world::MapLand land(std::move(*map));
    bool drawn = true;
    for (std::size_t part = 0; part < options.closer.size(); ++part) {
        mapgen::Frame frame = options.closer[part];
        frame.pixels = options.pixels;
        const std::string path = options.out + "/ground-" + std::to_string(part + 1) + ".png";
        drawn = drawn && mapgen::save(mapgen::ground(land, frame), path.c_str());
    }
    if (!drawn) {
        std::fprintf(stderr, "ersatsz-mapgen: could not write the pictures\n");
    }
    return drawn ? 0 : 1;
}

int run(const Options& options) {
    const auto start = std::chrono::steady_clock::now();
    std::filesystem::create_directories(options.out);
    if (!options.look.empty()) {
        return look(options);
    }

    const mapgen::Grid grid(options.across, options.sketch.seed);
    std::printf("seed %llu, %d squares each way, %.1f km a square\n",
                static_cast<unsigned long long>(options.sketch.seed), options.across,
                double{grid.square()} / 1000.0);
    const mapgen::Sketch sketch = mapgen::make_sketch(grid, options.sketch);
    std::printf("sketched in %.1f s\n", seconds_since(start));

    std::vector<float> ground = sketch.ground;
    // In the last steps the land rises faster where it is lifted late.
    const std::int32_t late_steps = std::clamp(options.erode.late, 1, options.erode.steps);
    std::vector<float> late_uplift = sketch.uplift;
    for (std::size_t square = 0; square < late_uplift.size(); ++square) {
        late_uplift[square] +=
            sketch.late[square] / (static_cast<float>(late_steps) * options.erode.years);
    }
    mapgen::IceSettings ice = options.ice;
    ice.seed = options.sketch.seed;
    std::vector<float> rain;
    std::vector<float> snow(ground.size());
    // The rock: how high the top of the old rock would stand if none had
    // been worn away, and how high the rock's surface is. To begin with both
    // are the ground.
    std::vector<float> top = sketch.ground;
    std::vector<float> rock = sketch.ground;
    for (std::int32_t step = 0; step < options.erode.steps; ++step) {
        // The rain changes as the mountains rise, but not fast. So does how
        // high the snow line is, in the metres the land is in while it is
        // worn: those are bigger than true metres once the land has grown
        // taller than it is to end up.
        if (step % 10 == 0) {
            rain = mapgen::rainfall(grid, ground);
            const float scale = std::min(mapgen::land_scale(options.erode, ground), 1.0F);
            for (Index square = 0; square < snow.size(); ++square) {
                snow[square] = mapgen::snow_line(grid, ice, square) / scale;
            }
        }
        const mapgen::Flow flow = mapgen::route(grid, ground, rain);
        if (step % 10 == 0) {
            report(step, ground, flow, seconds_since(start));
        }
        const bool late = step >= options.erode.steps - late_steps;
        const std::vector<float>& uplift = late ? late_uplift : sketch.uplift;
        const mapgen::Land land = {
            .uplift = uplift,
            .soft = sketch.soft,
            .rain = rain,
            .snow = snow,
            .top = top,
            .cover = sketch.cover,
            .seed = options.sketch.seed,
        };
        mapgen::wear(grid, flow, land, options.erode, ground, rock);
        for (std::size_t square = 0; square < top.size(); ++square) {
            top[square] += uplift[square] * options.erode.years;
        }
    }
    // The land is made as tall as it is to be, and what has been worn off
    // the rock and what lies on it are made deeper or shallower with it.
    const float scale = mapgen::land_scale(options.erode, ground);
    for (std::size_t square = 0; square < ground.size(); ++square) {
        top[square] = (top[square] - ground[square]) * scale;
        rock[square] = (ground[square] - rock[square]) * scale;
    }
    mapgen::scale_land(options.erode, ground);
    for (std::size_t square = 0; square < ground.size(); ++square) {
        top[square] = ground[square] + top[square];
        rock[square] = ground[square] - rock[square];
    }
    {
        // The ice, and then the sea. What the ice digs, it digs out of
        // whatever is there, rock or not.
        mapgen::glaciate(grid, mapgen::route(grid, ground, rain), ice, ground);
        const float rise = mapgen::raise_sea(ice, ground);
        for (std::size_t square = 0; square < ground.size(); ++square) {
            top[square] -= rise;
            rock[square] = std::min(rock[square] - rise, ground[square]);
        }
        mapgen::silt_inlets(grid, ice, ground);
        std::printf("the sea rose %.0f m\n", double{rise});
    }
    rain = mapgen::rainfall(grid, ground);
    mapgen::fill_puddles(grid, mapgen::route(grid, ground, rain), options.erode, ground);
    const mapgen::Flow flow = mapgen::route(grid, ground, rain);
    report(options.erode.steps, ground, flow, seconds_since(start));

    const std::vector<world::Map::Shaped> shaped =
        mapgen::shaped_by(grid, ground, flow, ice, rock, options.laid);
    std::vector<float> cover = sketch.cover;
    for (float& depth : cover) {
        depth *= scale;
    }
    const world::Map map = mapgen::chart(grid, ground, flow,
                                         {
                                             .seed = options.sketch.seed,
                                             .least_area = options.rivers * 1.0e6F,
                                             .relief = options.relief,
                                             .shaped = shaped,
                                             .top = top,
                                             .rock = rock,
                                             .cover = cover,
                                             .rain = rain,
                                             .bed_scale = scale,
                                         });
    report_shapes(map);
    const bool sound = write_map(options, map);
    const bool drawn = write_pictures(options, grid, sketch, ground, flow, rain) &&
                       mapgen::save(mapgen::shaping(grid, map, {.pixels = options.pixels}),
                                    (options.out + "/shaped.png").c_str()) &&
                       mapgen::save(mapgen::rocks(grid, map, {.pixels = options.pixels}),
                                    (options.out + "/rocks.png").c_str());
    if (!drawn) {
        std::fprintf(stderr, "ersatsz-mapgen: could not write the pictures\n");
    }
    std::printf("wrote %s in %.1f s\n", options.out.c_str(), seconds_since(start));
    return sound && drawn ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    try {
        const std::optional<Options> options = parse(argc, argv);
        if (!options) {
            std::fputs(kUsage, stderr);
            return 2;
        }
        return run(*options);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ersatsz-mapgen: %s\n", error.what());
        return 1;
    }
}
