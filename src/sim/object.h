#pragma once

#include "sim/ids.h"
#include "world/position.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// Objects, and the interface between them and the rules of their kinds.
// docs/simulation.md explains objects and turns.
namespace sim {

struct ObjectRef {
    ObjectId id = 0;

    bool operator==(const ObjectRef&) const = default;
};

using Value = std::variant<std::monostate, bool, double, std::string, world::Vec3, ObjectRef,
                           world::Position>;

using Values = std::vector<std::pair<std::string, Value>>;
[[nodiscard]] const Value* find_value(const Values& values, std::string_view name);
// Setting nothing removes the value.
void set_value(Values& values, std::string_view name, Value value);

// `from` is zero for messages from the host or a partition.
struct Message {
    ObjectId from = 0;
    std::string name;
    Values values;
};

// `owner` is zero for characters and for objects that lie in the world. A held
// object is where its holder is.
struct ObjectInfo {
    ObjectId id = 0;
    std::string_view kind;
    ObjectId owner = 0;
    world::Position position;
    world::Vec3 velocity;
};

// A position to lie at, or a holder.
using Destination = std::variant<world::Position, ObjectId>;

// One object's turn, or a partition's. Changes are applied together when the
// tick ends, or not at all.
class Turn {
public:
    Turn() = default;
    virtual ~Turn() = default;
    Turn(const Turn&) = delete;
    Turn& operator=(const Turn&) = delete;
    Turn(Turn&&) = delete;
    Turn& operator=(Turn&&) = delete;

    [[nodiscard]] virtual ObjectId get_self() const = 0;

    // Sees this partition and the ones next to it.
    [[nodiscard]] virtual std::optional<ObjectInfo> find_object(ObjectId id) const = 0;
    [[nodiscard]] virtual const Value* get_value(ObjectId id, std::string_view name) const = 0;

    // Lowest id first. A partition gets everything in it.
    [[nodiscard]] virtual std::vector<ObjectId> find_near(float reach) const = 0;
    [[nodiscard]] virtual world::Vec3 get_offset_to(ObjectId other) const = 0;
    [[nodiscard]] virtual std::vector<ObjectId> get_held_objects(ObjectId holder) const = 0;

    [[nodiscard]] virtual const std::vector<Message>& get_messages() const = 0;

    // In a partition's turn, id zero is the partition itself.
    virtual void set_value(ObjectId id, std::string_view name, Value value) = 0;

    virtual void give(ObjectId id, const Destination& destination) = 0;

    // It exists from the next tick. Returns zero if there is no such kind.
    virtual ObjectId make(std::string_view kind, const Destination& destination, Values values) = 0;

    virtual void destroy(ObjectId id) = 0;

    // The receiver may never read it.
    virtual void send_message(ObjectId to, std::string name, Values values) = 0;

    virtual void send_to_world(std::string name, Values values) = 0;

    // For this tick only, and only for objects that walk.
    virtual void set_velocity(world::Vec3 velocity) = 0;
};

class Kind {
public:
    Kind() = default;
    virtual ~Kind() = default;
    Kind(const Kind&) = delete;
    Kind& operator=(const Kind&) = delete;
    Kind(Kind&&) = delete;
    Kind& operator=(Kind&&) = delete;

    virtual void step(Turn& turn) const = 0;

    [[nodiscard]] virtual bool is_usable() const {
        return false;
    }
    // The turn of an object that `character` uses. `with` is another object
    // that the character holds, or zero.
    virtual void use(Turn& /*turn*/, ObjectId /*character*/, ObjectId /*with*/) const {}
};

using Kinds = std::map<std::string, std::unique_ptr<Kind>, std::less<>>;

// An object with this value is solid: a box of this size in metres, from its
// position as the lowest corner.
inline constexpr std::string_view kBox = "box";

// An object with this value set to true has a body like a character's.
inline constexpr std::string_view kWalks = "walks";

} // namespace sim
