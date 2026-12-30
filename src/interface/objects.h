#pragma once

#include "render/math.h"
#include "render/scene.h"
#include "sim/ids.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

struct lua_State;

// Lets the interface's scripts see the objects in the world.
namespace interface {

using ObjectValue =
    std::variant<std::monostate, bool, double, std::string, render::Vec3, sim::ObjectId>;

using ObjectValues = std::vector<std::pair<std::string, ObjectValue>>;

// `x` and `y` are where the top of the object is, as a share of the player's part of the
// window. That can be outside it. `distance` is from the character, in metres.
struct ObjectInView {
    sim::ObjectId object;
    float x = 0.0F;
    float y = 0.0F;
    float distance = 0.0F;
    bool hidden = false; // behind something solid
};

// Changes how an object is drawn. More kinds of change can be added here.
struct Style {
    std::optional<render::Rgba> tint; // mixed in, with `a` as how much
};

// For one frame, on the screen of the character's player.
struct StyledObject {
    sim::ObjectId character;
    sim::ObjectId object;
    Style style;
};

class ObjectSource {
public:
    ObjectSource() = default;
    virtual ~ObjectSource() = default;
    ObjectSource(const ObjectSource&) = delete;
    ObjectSource& operator=(const ObjectSource&) = delete;
    ObjectSource(ObjectSource&&) = delete;
    ObjectSource& operator=(ObjectSource&&) = delete;

    // `name` can also be "kind", "owner", "velocity" or "forward".
    [[nodiscard]] virtual ObjectValue read_object(sim::ObjectId /*object*/,
                                                  std::string_view /*name*/) const {
        return {};
    }

    // All of its values but the positions, in order of name.
    [[nodiscard]] virtual ObjectValues read_values(sim::ObjectId /*object*/) const {
        return {};
    }

    // Lowest id first.
    [[nodiscard]] virtual std::vector<sim::ObjectId>
    find_held_objects(sim::ObjectId /*holder*/) const {
        return {};
    }

    // Returns what is on the screen of the character's player, within `reach` metres of
    // it, furthest from the camera first. `aspect` is the width of that over its height.
    [[nodiscard]] virtual std::vector<ObjectInView>
    find_objects_in_view(sim::ObjectId /*character*/, float /*reach*/, float /*aspect*/) const {
        return {};
    }
};

// Lets scripts read the values of objects as object.NAME.
void add_object_fields(lua_State* L);

// Scripts can only read objects while there is a source. Null removes it.
void set_object_source(lua_State* L, const ObjectSource* source);
// Raises an error in the script if there is none.
[[nodiscard]] const ObjectSource& get_object_source(lua_State* L);

void push_object(lua_State* L, sim::ObjectId object);
[[nodiscard]] sim::ObjectId get_object(lua_State* L, int index);
// Returns the values in a table, or none for nil.
[[nodiscard]] ObjectValues get_object_values(lua_State* L, int index);

// host.get_held(object) and host.get_values(object)
int push_held_objects(lua_State* L);
int push_object_values(lua_State* L);

} // namespace interface
