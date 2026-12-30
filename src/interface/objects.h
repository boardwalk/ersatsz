#pragma once

#include "render/math.h"
#include "render/scene.h"
#include "sim/ids.h"

#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

struct lua_State;

// Lets the interface's scripts see the objects in the world.
namespace interface {

using ObjectValue =
    std::variant<std::monostate, bool, double, std::string, render::Vec3, sim::ObjectId>;

// `x` and `y` are where the top of the object is, as a share of the window. That can be
// outside it. `distance` is from the character, in metres.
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

    // `name` can also be "kind", "owner" or "velocity".
    [[nodiscard]] virtual ObjectValue read_object(sim::ObjectId /*object*/,
                                                  std::string_view /*name*/) const {
        return {};
    }

    // Returns what is on the screen of the character's player, within `reach` metres of
    // it, furthest from the camera first. `aspect` is the window's width over its height.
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

} // namespace interface
