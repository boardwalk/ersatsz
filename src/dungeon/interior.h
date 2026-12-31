#pragma once

#include "dungeon/generator.h"
#include "script/machine.h"
#include "script/scripts.h"
#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Runs the scripts of the kinds of object that bring ground with them: what stands
// outside, and the rooms inside. The scripts must do the same on every machine, and an
// error in one stops the game.
namespace dungeon {

// The host gives these values to every object of a place (game/object_messages.h), so a
// script cannot use the names for its own.
inline constexpr std::array<std::string_view, 6> kEngineValues = {
    "at", "dungeon", "index", "kind", "making", "orientation",
};

struct Part {
    world::Shape shape = world::Shape::Box;
    world::Box box;
    world::Side high_side = world::Side::East; // only for ramps
};

using ObjectValues = decltype(world::LevelObject::values);

// `at` is in cells, and may be between them.
struct PlacedObject {
    std::string kind;
    world::Vec3 at;
    ObjectValues values;
    world::Orientation orientation;
};

// `middle` is that of the opening, and `to` the middle of the foot on the other side. Both
// are in cells, and may be between them.
struct Exit {
    world::Vec3 middle;
    world::Orientation orientation;
    std::optional<world::Vec3> to;
    world::Orientation to_orientation;
};

// The type Level in assets/types/dungeon.luau describes these. Positions are in cells
// from the lowest corner of the box that the rooms are cut out of.
struct Interior {
    std::vector<std::vector<world::Box>> spaces;
    std::vector<Part> parts;
    std::vector<PlacedObject> objects;
    std::optional<Exit> exit;
    std::vector<world::Cell> circuit;
    std::vector<std::string> room_names;
    std::vector<std::array<world::Cell, 2>> drops;
    std::vector<std::array<world::Cell, 2>> doors;
};

// The type Outside describes these. Positions are in cells from the object. `inside` has
// no size if there are no rooms.
struct OutsideParts {
    world::Box inside;
    std::vector<Part> parts;
    std::vector<world::Box> holes;
    std::vector<world::Box> blocked;
    world::Vec3 entrance;
    std::vector<PlacedObject> objects;
    ObjectValues values;
};

struct Design {
    OutsideParts outside;
    // False if the kind makes no rooms there.
    bool has_rooms = false;
    // Nothing if it was not asked for, has no rooms, or no attempt worked out.
    std::optional<Interior> interior;
};

// The scripts in a Lua state of their own, which only one thread at a time can use.
class Designer {
public:
    explicit Designer(script::SharedCompiled scripts);

    [[nodiscard]] std::vector<Kind> read_kinds() const;

    // Returns nothing if the kind brings no ground. Stops if it has no such plan.
    [[nodiscard]] std::optional<Claim> read_claim(std::string_view kind,
                                                  std::string_view plan) const;

    // Returns nothing if the kind brings no ground, or the ground there is unsuitable.
    [[nodiscard]] std::optional<Design> make_design(const Request& request, const Ground& ground,
                                                    bool with_inside) const;

    // Returns every room design of every kind by itself, for tests.
    [[nodiscard]] std::vector<Interior> make_samples() const;

private:
    // Pushes the function of the kind, or returns false and pushes nothing.
    [[nodiscard]] bool push_function(std::string_view kind, const char* name) const;

    script::Machine machine_;
    // A table of the kinds that bring ground, by name.
    int kinds_ref_ = LUA_NOREF;
};

} // namespace dungeon
