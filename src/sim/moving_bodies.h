#pragma once

#include "record/value.h"
#include "sim/body.h"
#include "sim/ids.h"
#include "sim/state_hash.h"
#include "sim/touches.h"
#include "world/orientation.h"
#include "world/position.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

// The bodies in one partition that can move. docs/simulation.md explains bodies.
namespace sim {

// The physics engine numbers its bodies. The ground and still objects come first, then the
// bodies that can move, and then copies of those in the columns beside this one.
inline constexpr std::uint32_t kFirstMoving = 5120;
inline constexpr std::uint32_t kFirstCopy = 7168;
inline constexpr std::uint32_t kMostBodies = 8192;

// Everything that a new body starts with.
struct BodyStart {
    world::Position position;
    world::Orientation orientation;
    world::Vec3 velocity;
    world::Vec3 angular_velocity;
};

struct MovingBody {
    ObjectId id;
    // It has to be the same on every machine, because the physics engine goes by it.
    std::uint32_t index = 0;
    BodyDescription description;
    // The controls that its player held in the tick before.
    std::vector<std::string> held_controls;
    std::vector<Touch> touches;
    // The object's own, as the last tick left them. If the object has others now, something
    // has put it there.
    world::Position position;
    world::Orientation orientation;

    // From its own turn, until all turns are over.
    struct Wishes {
        std::optional<world::Position> position;
        std::optional<world::Vec3> velocity;
        std::optional<world::Vec3> angular_velocity;
        std::optional<world::Position> destination;
    };
    Wishes wishes;

    // Its middle when the tick began, from the partition's origin.
    world::Vec3 start;
    // True if it was sent somewhere or went through a portal in this tick. The exit is only
    // set if that is over another column.
    bool has_travelled = false;
    std::optional<world::Position> travel_exit;
};

// A body in another column, near enough to touch those here.
struct BodyCopy {
    ObjectId id;
    BodyDescription description;
    BodyStart start;
    bool is_active = true;
};

// The box around something in the world.
struct Extent {
    world::Position middle;
    world::Vec3 half;
};

class MovingBodies {
public:
    MovingBodies(JPH::PhysicsSystem& physics, const world::Position& origin)
        : physics_(physics), origin_(origin) {}

    // Lowest id first.
    [[nodiscard]] const std::vector<MovingBody>& get_all() const {
        return bodies_;
    }
    [[nodiscard]] std::vector<MovingBody>& get_all() {
        return bodies_;
    }
    // Throws if it is not here.
    [[nodiscard]] const MovingBody& get(ObjectId id) const;
    [[nodiscard]] MovingBody& get(ObjectId id);

    // `index` is only given for one that was saved.
    MovingBody& add(ObjectId id, const BodyDescription& description, const BodyStart& start,
                    std::optional<std::uint32_t> index = std::nullopt);
    // It may not fit where it is. Then it is pushed out.
    void set_description(MovingBody& body, const BodyDescription& description);
    void remove(ObjectId id);
    void clear();

    [[nodiscard]] BodyStart read(const MovingBody& body) const;
    // From the partition's origin.
    [[nodiscard]] world::Vec3 get_middle(const MovingBody& body) const;
    void put(const MovingBody& body, const world::Position& position,
             world::Orientation orientation);
    void set_velocities(const MovingBody& body, world::Vec3 velocity, world::Vec3 angular_velocity);
    // `at` is a position in the world. Without one, it does not turn the body.
    void push(const MovingBody& body, world::Vec3 impulse,
              const std::optional<world::Position>& at);
    [[nodiscard]] BodyCopy copy(const MovingBody& body) const;

    [[nodiscard]] Extent measure(const MovingBody& body) const;
    // Call before something there changes or goes away. Jolt does not wake what lies on it.
    void wake_around(const Extent& extent);

    // The copies last until the end of the tick.
    void set_copies(const std::vector<BodyCopy>& copies);
    // Gives them the velocities that their bodies got in the turns.
    void update_copies(const std::vector<BodyCopy>& copies);
    void clear_copies();

    // The physics engine's own state of a body: also whether it sleeps.
    [[nodiscard]] record::Bytes save(const MovingBody& body) const;
    // Returns false if that is damaged.
    [[nodiscard]] bool restore(const MovingBody& body, const record::Bytes& saved);
    void add_to_hash(StateHasher& hasher, const MovingBody& body) const;

private:
    void create(std::uint32_t index, ObjectId id, const BodyDescription& description,
                const BodyStart& start, bool is_active);
    void destroy(std::uint32_t index);
    [[nodiscard]] std::uint32_t find_free_index() const;
    [[nodiscard]] JPH::Body& get_body(std::uint32_t index) const;

    JPH::PhysicsSystem& physics_;
    world::Position origin_;
    std::vector<MovingBody> bodies_;
    std::set<std::uint32_t> used_;
    std::uint32_t copy_count_ = 0;
};

} // namespace sim
