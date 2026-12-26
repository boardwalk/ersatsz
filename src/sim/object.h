#pragma once

#include "sim/body.h"
#include "sim/ids.h"
#include "sim/input.h"
#include "world/position.h"

#include <cstdint>
#include <functional>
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

// `from` is zero for messages from the host or a partition, and for requests.
struct Message {
    ObjectId from = 0;
    std::string name;
    Values values;
    bool is_request = false;
};

enum class ValueType : std::uint8_t { Boolean, Number, String, Vector, Object };

// The values of each request that a kind accepts, by name.
using RequestTypes =
    std::map<std::string, std::map<std::string, ValueType, std::less<>>, std::less<>>;

// Returns true for a known request with exactly its values, of the right types.
[[nodiscard]] bool is_valid_request(const RequestTypes& types, std::string_view name,
                                    const Values& values);

// `owner` is zero for objects that lie in the world, and a held one is with it.
struct ObjectInfo {
    ObjectId id = 0;
    std::string_view kind;
    ObjectId owner = 0;
    world::Position position;
    world::Vec3 velocity;
};

// A position to lie at, or a holder.
using Destination = std::variant<world::Position, ObjectId>;

// One object's turn, or a partition's. Its body moves at once, and its changes
// are applied together when the tick ends, or not at all.
class Turn {
public:
    Turn() = default;
    virtual ~Turn() = default;
    Turn(const Turn&) = delete;
    Turn& operator=(const Turn&) = delete;
    Turn(Turn&&) = delete;
    Turn& operator=(Turn&&) = delete;

    [[nodiscard]] virtual ObjectId get_self() const = 0;
    [[nodiscard]] virtual std::uint64_t get_tick() const = 0;

    // Sees this partition and the ones next to it.
    [[nodiscard]] virtual std::optional<ObjectInfo> find_object(ObjectId id) const = 0;
    [[nodiscard]] virtual const Value* get_value(ObjectId id, std::string_view name) const = 0;

    // Lowest id first. A partition gets everything in it.
    [[nodiscard]] virtual std::vector<ObjectId> find_near(float reach) const = 0;
    [[nodiscard]] virtual world::Vec3 get_offset_to(ObjectId other) const = 0;
    [[nodiscard]] virtual std::vector<ObjectId> get_held_objects(ObjectId holder) const = 0;

    [[nodiscard]] virtual const std::vector<Message>& get_messages() const = 0;
    // From the character's player, and valid for its kind.
    [[nodiscard]] virtual const std::vector<Message>& get_requests() const = 0;

    // Its player's controls, in the turn of a character. Null in other turns.
    [[nodiscard]] virtual const Controls* get_controls() const = 0;

    // Null without a body, or without ground around the object.
    [[nodiscard]] virtual Body* get_body() = 0;
    [[nodiscard]] virtual const Solids* get_solids() const = 0;

    // In metres. Returns nothing for an object that cannot be used now.
    [[nodiscard]] virtual std::optional<float> get_use_reach(ObjectId id) const = 0;
    // Runs the kind's `use` in a turn of the object's own. `with` may be zero.
    virtual void use(ObjectId id, ObjectId with) = 0;

    // Only an object's own turn sets its values. Others can send it a message.
    virtual void set_value(std::string_view name, Value value) = 0;

    virtual void give(ObjectId id, const Destination& destination) = 0;

    // It exists from the next tick. Returns zero if there is no such kind.
    virtual ObjectId make(std::string_view kind, const Destination& destination, Values values) = 0;

    virtual void destroy(ObjectId id) = 0;

    // The receiver may never read it.
    virtual void send_message(ObjectId to, std::string name, Values values) = 0;

    virtual void send_to_world(std::string name, Values values) = 0;
};

// A box. `middle` is from the object's position. With a body, x is the way it
// faces.
struct LookPart {
    world::Vec3 size;
    world::Vec3 middle;
    world::Vec3 color; // red, green and blue

    bool operator==(const LookPart&) const = default;
};

// A model with bones. Only for an object with a body.
struct LookModel {
    // A box that goes along with a bone, in the bone's own directions.
    struct Attached {
        std::string bone;
        LookPart box;

        bool operator==(const Attached&) const = default;
    };

    std::string file; // under assets/
    float height = 0.0F;
    world::Vec3 color;
    std::vector<Attached> attached;

    bool operator==(const LookModel&) const = default;
};

// Says how to draw an object. The simulation never uses it.
struct Look {
    std::vector<LookPart> parts;
    std::optional<LookModel> model;
};

// A model plays this: a clip, or a mix of clips for walking and running.
struct Animation {
    struct Pace {
        std::string clip;
        float speed = 0.0F;

        bool operator==(const Pace&) const = default;
    };

    std::string clip; // empty with `paces`
    float from = 0.0F;
    float speed = 1.0F;
    bool once = false;
    std::optional<float> at;
    std::string above; // a bone, or empty for the whole model
    std::optional<float> fade;
    std::vector<Pace> paces;

    bool operator==(const Animation&) const = default;
};

// The result of a `get_` function of a kind, and all values that it depends on.
template <typename T> struct Answer {
    T result = {};
    Values read_values;
    // Of the motion, for a function that gets it.
    Values read_motion;
};

[[nodiscard]] bool is_current(const Values& read_values, const Values& values);

inline constexpr double kDecayTime = 600.0; // seconds, for kinds that do not say

class Kind {
public:
    Kind() = default;
    virtual ~Kind() = default;
    Kind(const Kind&) = delete;
    Kind& operator=(const Kind&) = delete;
    Kind(Kind&&) = delete;
    Kind& operator=(Kind&&) = delete;

    virtual void step(Turn& turn) const = 0;

    [[nodiscard]] virtual Answer<std::optional<float>>
    get_use_reach(const Values& /*values*/) const {
        return {};
    }
    // The turn of an object that `user` uses, with another object or zero.
    virtual void use(Turn& /*turn*/, ObjectId /*user*/, ObjectId /*with*/) const {}

    // In seconds of world time.
    [[nodiscard]] virtual double get_decay_time(const Values& /*values*/) const {
        return kDecayTime;
    }

    // Only for drawing. Returns nothing for a kind that does not say.
    [[nodiscard]] virtual Answer<std::optional<Look>> get_look(const Values& /*values*/) const {
        return {};
    }

    // Only for drawing a model. `motion` is in order of name, like `values`.
    // Later animations cover the earlier ones.
    [[nodiscard]] virtual Answer<std::vector<Animation>>
    get_animations(const Values& /*values*/, const Values& /*motion*/) const {
        return {};
    }

    [[nodiscard]] virtual const RequestTypes& get_request_types() const {
        static const RequestTypes none;
        return none;
    }
};

using Kinds = std::map<std::string, std::unique_ptr<Kind>, std::less<>>;

// An object with this value is solid: a box of this size in metres, from its
// position as the lowest corner.
inline constexpr std::string_view kBox = "box";

// The world time in seconds when a lying object disappears.
inline constexpr std::string_view kDecaysAt = "decays_at";

// Set to true for a body like a character's, or for ground around an object without one.
inline constexpr std::string_view kWalks = "walks";
inline constexpr std::string_view kNeedsGround = "needs_ground";

// The way a body faces along the ground, which its script sets and portals turn,
// and the count of times that it used a portal or was sent elsewhere.
inline constexpr std::string_view kFacing = "facing";
inline constexpr std::string_view kTravels = "travels";

// A lying object with this place is a portal to there, and kFacing its way through.
inline constexpr std::string_view kLeadsTo = "leads_to";
inline constexpr std::string_view kQuarterTurns = "quarter_turns";

// The hit shape of an object with a body. See Hits in docs/simulation.md.
inline constexpr std::string_view kHitFrom = "hit_from";
inline constexpr std::string_view kHitTo = "hit_to";
inline constexpr std::string_view kHitRadius = "hit_radius";

// The capsule that others collide with in place of a body's upright one.
inline constexpr std::string_view kBodyFrom = "body_from";
inline constexpr std::string_view kBodyTo = "body_to";
inline constexpr std::string_view kBodyRadius = "body_radius";

} // namespace sim
