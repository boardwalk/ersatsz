#pragma once

#include "sim/body.h"
#include "sim/ids.h"
#include "sim/input.h"
#include "world/orientation.h"
#include "world/position.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// Objects, and the interface between them and the rules of their kinds (docs/simulation.md).
namespace sim {

using Value = std::variant<std::monostate, bool, double, std::string, world::Vec3, ObjectId,
                           world::Position, world::Orientation>;

using Values = std::vector<std::pair<std::string, Value>>;
[[nodiscard]] const Value* find_value(const Values& values, std::string_view name);
// Setting nothing removes the value.
void set_value(Values& values, std::string_view name, Value value);

// `from` is zero for messages from the host or a partition, and for requests.
struct Message {
    ObjectId from;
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
    ObjectId id;
    std::string_view kind;
    ObjectId owner;
    world::Position position;
    world::Vec3 velocity;
    world::Orientation orientation;
    world::Vec3 angular_velocity;
};

// A position to lie at, or a holder.
using Destination = std::variant<world::Position, ObjectId>;

// One object's turn, or a partition's. Its changes are applied together when all turns are
// over, or not at all.
class Turn {
public:
    Turn() = default;
    virtual ~Turn() = default;
    Turn(const Turn&) = delete;
    Turn& operator=(const Turn&) = delete;
    Turn(Turn&&) = delete;
    Turn& operator=(Turn&&) = delete;

    [[nodiscard]] virtual ObjectId get_self() const = 0;
    // Both in seconds. The second is the time that this turn covers.
    [[nodiscard]] virtual double get_world_time() const = 0;
    [[nodiscard]] virtual double get_seconds() const = 0;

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

    // Null without a body that can move, or without ground around the object.
    [[nodiscard]] virtual Body* get_body() = 0;
    [[nodiscard]] virtual const Solids* get_solids() const = 0;

    // In metres. Returns nothing for an object that cannot be used now.
    [[nodiscard]] virtual std::optional<float> get_use_reach(ObjectId id) const = 0;
    // Runs the kind's `use` in a turn of the object's own. `with` may be zero.
    virtual void use(ObjectId id, ObjectId with) = 0;

    // Only an object's own turn sets its values. Others can send it a message.
    virtual void set_value(std::string_view name, Value value) = 0;
    virtual void set_orientation(world::Orientation orientation) = 0;

    virtual void give(ObjectId id, const Destination& destination) = 0;
    // Returns false if the turn so far has destroyed the holder, or put it inside `id`.
    // `id` is zero for an object that is still to be made.
    [[nodiscard]] virtual bool can_put_inside(ObjectId id, ObjectId holder) const = 0;
    [[nodiscard]] virtual bool has_kind(std::string_view kind) const = 0;

    // It exists from the next tick. Returns zero if there is no such kind.
    virtual ObjectId make(std::string_view kind, const Destination& destination, Values values,
                          world::Orientation orientation, world::Vec3 velocity) = 0;

    // Pushes any body once, in kg m/s. Without a place, it does not turn the body.
    virtual void push(ObjectId id, world::Vec3 impulse,
                      const std::optional<world::Position>& at) = 0;

    virtual void destroy(ObjectId id) = 0;

    virtual void send_message(ObjectId to, std::string name, Values values) = 0;
};

// A box, or a ball with `size` across it. `middle` is from the object's position, in the
// object's own directions.
struct LookPart {
    bool is_round = false;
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

    [[nodiscard]] virtual double get_decay_time(const Values& /*values*/) const {
        return kDecayTime;
    }

    // Returns nothing for an object without a body, and asks no kind that never has one.
    [[nodiscard]] virtual bool can_have_body() const {
        return false;
    }
    [[nodiscard]] virtual Answer<std::optional<BodyDescription>>
    get_body(const Values& /*values*/) const {
        return {};
    }

    // Only for drawing. Returns nothing for a kind that does not say.
    [[nodiscard]] virtual Answer<std::optional<Look>> get_look(const Values& /*values*/) const {
        return {};
    }

    // Only for drawing a model. `motion` is in order of name, like `values`.
    [[nodiscard]] virtual Answer<std::vector<Animation>>
    get_animations(const Values& /*values*/, const Values& /*motion*/) const {
        return {};
    }

    [[nodiscard]] virtual const RequestTypes& get_request_types() const {
        static const RequestTypes none;
        return none;
    }
};

// The name that a player gave their character. The host sets it when the character joins.
inline constexpr std::string_view kName = "name";
// Of that player's account, separated by commas.
inline constexpr std::string_view kAccountFlags = "account_flags";

// The world time in seconds when a lying object disappears.
inline constexpr std::string_view kDecaysAt = "decays_at";

// Set to true for ground around an object without a body.
inline constexpr std::string_view kNeedsGround = "needs_ground";

// The count of times that a body used a portal or was sent elsewhere.
inline constexpr std::string_view kTravels = "travels";

// A lying object with this place is a portal to there, and forward is its way through.
// Without an orientation for the other side, it does not turn what goes through.
inline constexpr std::string_view kLeadsTo = "leads_to";
inline constexpr std::string_view kExitOrientation = "exit_orientation";

} // namespace sim
