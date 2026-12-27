#pragma once

#include "script/scripts.h"
#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Runs the scripts in assets/dungeon, which design what is inside the envelope
// of a dungeon. All positions are in cells from its lowest corner. The scripts
// must do the same on every machine, and an error in one stops the game.
namespace dungeon {

struct Part {
    world::Shape shape = world::Shape::Box;
    world::Box box;
    world::Side high_side = world::Side::East; // only for ramps
};

using ObjectValues = decltype(world::LevelObject::values);

struct InteriorObject {
    std::string kind;
    world::Cell cell;
    ObjectValues values;
};

struct Exit {
    world::Cell cell;
    world::Side side = world::Side::East;
};

// The type Level in assets/types/dungeon.luau describes these.
struct Interior {
    std::uint32_t attempt = 0;
    std::vector<std::vector<world::Box>> spaces;
    std::vector<Part> parts;
    std::vector<InteriorObject> objects;
    std::optional<Exit> exit;
    std::vector<world::Cell> circuit;
    std::vector<std::string> room_names;
    std::vector<std::array<world::Cell, 2>> drops;
    std::vector<std::array<world::Cell, 2>> doors;
};

struct Request {
    std::string_view kind;
    std::uint64_t seed = 0;
    world::Cell size;
    world::Cell entrance;
    std::uint32_t first_attempt = 0;
};

// `shape` is the usual size of the envelope: columns east, floors, and columns south.
struct Kind {
    std::string name;
    world::Cell shape;
};
// The kinds in assets/dungeon/kinds.luau.
[[nodiscard]] std::vector<Kind> get_kinds(const script::SharedScripts& scripts);

// Returns nothing if no attempt works out.
[[nodiscard]] std::optional<Interior> make_interior(const script::SharedScripts& scripts,
                                                    const Request& request);

// Returns every room design by itself, for tests.
[[nodiscard]] std::vector<Interior> make_samples(const script::SharedScripts& scripts);

// The contents of assets/types/dungeon.luau.
[[nodiscard]] std::string_view get_script_types();

} // namespace dungeon
