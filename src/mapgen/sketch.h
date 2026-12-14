#pragma once

#include "mapgen/grid.h"

#include <cstdint>
#include <vector>

namespace mapgen {

// The most plates a sketch can have.
constexpr std::int32_t kMostPlates = 64;

struct SketchSettings {
    std::uint64_t seed = 1;
    // How many plates the world's crust is in.
    std::int32_t plates = 40;
    // How much of the world is land to begin with, as a part of the whole. Less
    // is left when the sea has risen.
    float land = 0.30F;
    // How fast the land rises where it rises fastest, in metres a year.
    float uplift = 4.0e-4F;
};

// Where the land and the sea are to be, and how fast the land is pushed up:
// what the rivers are then let loose on.
//
// The world's crust is in plates, each drifting its own way and each either
// continent or ocean floor. Where two run into each other the land is pushed
// up: a broad range between two continents, a range along the coast where
// ocean floor goes under a continent, a line of islands between two ocean
// floors, a long narrow valley where two continents pull apart. Away from
// all that most of a continent hardly moves: some broad parts of it rise,
// some sink, and some are lifted late and all together.
struct Sketch {
    // How high each square starts, in metres above the sea. Land starts low
    // and nearly flat; the sea floor starts where it stays.
    std::vector<float> ground;
    // How fast each square rises, in metres a year. Less than nothing is
    // sinking.
    std::vector<float> uplift;
    // How many metres each square is lifted besides, late on: broad parts of
    // a continent that rise all together, too lately for the rivers to have
    // cut them up, and so stand high and nearly level with steep edges.
    std::vector<float> late;
    // How easily the rock of each square wears, against the usual: more
    // than one is soft.
    std::vector<float> soft;
    // How far down from its top the rock of each square is in beds, in
    // metres: below that it is all one kind. Nothing where old hard rock
    // comes to the surface.
    std::vector<float> cover;
    // Which plate each square is on, for pictures.
    std::vector<std::uint8_t> plate;
};

[[nodiscard]] Sketch make_sketch(const Grid& grid, const SketchSettings& settings);

} // namespace mapgen
