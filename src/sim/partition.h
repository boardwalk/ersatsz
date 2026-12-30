#pragma once

#include "physics/layers.h"
#include "sim/body.h"
#include "sim/convert.h"
#include "sim/ground_slots.h"
#include "sim/moving_bodies.h"
#include "sim/queries.h"
#include "sim/shapes.h"
#include "sim/shared_shapes.h"
#include "sim/surroundings.h"
#include "sim/touches.h"
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/StateRecorderImpl.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// A partition: the bodies in one column of sectors and the ground near them. Only
// sim.cpp uses this. docs/simulation.md explains partitions.
namespace sim {

// A body on its way to another partition.
struct BodyTransfer {
    ObjectId id;
    BodyDescription description;
    BodyStart start;
    std::vector<std::string> held_controls;
    std::vector<Touch> touches;
    bool travelled = false;
    world::Sector from_column;
};

// The bodies in one column that can move, and the ground and still objects near them and near
// the objects that need it.
class Partition final : public Solids {
public:
    Partition(SharedShapes& shared, world::Sector column)
        : shared_(shared), column_(column),
          origin_(world::make_position(world::get_first_cell(column))) {
        physics_.Init(kMostBodies, 0, 4096, 4096, broad_phase_layers_, layer_vs_broad_phase_,
                      layer_vs_layer_);
        // The same pieces must always get the same ids, or machines would
        // differ.
        std::uint32_t id = 0;
        for (const SharedShapes::StartChunk& still : shared_.start_chunks) {
            add_body(still.shape, get_corner(still.chunk), id);
            id += 1;
        }
        if (id + kSlots >= kFirstMoving) {
            throw std::runtime_error("a level has too much ground");
        }
        JPH::PhysicsSettings settings = physics_.GetPhysicsSettings();
        // Jolt would take an old result for a new shape in the same place.
        settings.mUseBodyPairContactCache = false;
        physics_.SetPhysicsSettings(settings);
        physics_.SetContactListener(&touches_);
        first_ground_id_ = id;
        first_still_id_ = first_ground_id_ + kSlots;
        update_still_bodies();
        update_fall_limit();
    }
    ~Partition() override {
        release_shapes();
    }
    Partition(const Partition&) = delete;
    Partition& operator=(const Partition&) = delete;
    Partition(Partition&&) = delete;
    Partition& operator=(Partition&&) = delete;

    [[nodiscard]] const world::Position& get_origin() const {
        return origin_;
    }
    [[nodiscard]] bool is_empty() const {
        return bodies_.get_all().empty() && ground_users_.empty();
    }
    [[nodiscard]] MovingBodies& get_bodies() {
        return bodies_;
    }
    [[nodiscard]] const MovingBodies& get_bodies() const {
        return bodies_;
    }
    [[nodiscard]] const std::vector<world::Portal>& get_portals() const {
        return portals_;
    }
    [[nodiscard]] std::vector<world::Cell> get_chunks() const {
        std::vector<world::Cell> chunks;
        chunks.reserve(slots_.size());
        for (const std::int32_t slot : slots_) {
            chunks.push_back(get_chunk_in_slot(column_, slot));
        }
        return chunks;
    }

    void clear_ground_users() {
        ground_users_.clear();
    }
    void add_ground_user(ObjectId id, const world::Position& position) {
        ground_users_.emplace_back(id, get_ground_chunk(position));
    }
    [[nodiscard]] bool has_ground_user(ObjectId id) const {
        return std::ranges::contains(ground_users_, id,
                                     [](const auto& each) { return each.first; });
    }

    [[nodiscard]] BodyView get_view(const MovingBody& body) const {
        const BodyStart now = bodies_.read(body);
        const Capsule outline = make_outline(body.description.shape, now.orientation);
        BodyView view{
            .feet = now.position,
            .velocity = now.velocity,
            .orientation = now.orientation,
            .on_ground = false,
            .ground_up = {0.0F, 1.0F, 0.0F},
            .shape = outline,
        };
        // Looks down from the middle, a little further than its lowest point.
        constexpr float kFurther = 0.1F;
        constexpr float kSteepest = 0.64F; // the cosine of 50 degrees
        const float radius = outline.radius * 0.8F;
        const world::Vec3 middle = get_middle_height(outline);
        const std::optional<CastHit> ground =
            queries_.cast(world::add_offset(now.position, middle),
                          {0.0F, -std::max(middle.y - radius + kFurther, kFurther), 0.0F}, radius,
                          Queries::Targets::Solid, body.id);
        if (ground) {
            view.on_ground = true;
            if (ground->normal.y >= kSteepest) {
                view.ground_up = ground->normal;
            }
        }
        return view;
    }

    [[nodiscard]] std::optional<float>
    measure_ground_below(ObjectId ignored, const world::Position& from, float reach) const {
        const std::optional<CastHit> hit =
            queries_.cast(from, {0.0F, -reach, 0.0F}, 0.0F, Queries::Targets::Solid, ignored);
        return hit ? std::optional(hit->distance) : std::nullopt;
    }

    // Finds what never moves straight below a position, within `reach`.
    [[nodiscard]] std::optional<world::Position> find_ground(const world::Position& from,
                                                             float reach) const {
        const std::optional<CastHit> hit =
            queries_.cast(from, {0.0F, -reach, 0.0F}, 0.0F, Queries::Targets::Still, {});
        return hit ? std::optional(world::add_offset(from, {0.0F, -hit->distance, 0.0F}))
                   : std::nullopt;
    }

    [[nodiscard]] float measure_clear_distance(const world::Position& from, world::Vec3 offset,
                                               float radius) const {
        const float length =
            std::sqrt((offset.x * offset.x) + (offset.y * offset.y) + (offset.z * offset.z));
        if (length <= 0.0F) {
            return 0.0F;
        }
        const std::optional<CastHit> hit =
            queries_.cast(from, offset, radius, Queries::Targets::Still, {});
        return hit ? hit->distance : length;
    }

    // Portals stop it, because only bodies go through them.
    [[nodiscard]] std::optional<PathHit> find_path_hit(const world::Position& from,
                                                       world::Vec3 offset, float radius,
                                                       float body_radius,
                                                       ObjectId ignored) const override {
        const world::Position end = world::add_offset(from, offset);
        std::optional<float> stop;
        for (const world::Portal& each : portals_) {
            if (const std::optional<float> share = world::find_portal_crossing(each, from, end)) {
                stop = std::min(*share, stop.value_or(1.0F));
            }
        }
        world::Vec3 way = offset * stop.value_or(1.0F);
        const float length = convert_to_jolt(way).Length();
        std::optional<PathHit> found =
            stop ? std::optional(PathHit{.distance = length, .object = {}}) : std::nullopt;
        if (const std::optional<CastHit> still =
                queries_.cast(from, way, radius, Queries::Targets::Still, ignored)) {
            found = PathHit{.distance = still->distance, .object = still->object};
            way = way * (still->distance / std::max(length, 1.0e-6F));
        }
        if (const std::optional<CastHit> moving =
                queries_.cast(from, way, body_radius, Queries::Targets::Moving, ignored)) {
            found = PathHit{.distance = moving->distance, .object = moving->object};
        }
        return found;
    }

    // Asks the physics engine for every body it has, so that nothing can be
    // forgotten. Those that nothing collides with are left out.
    void collect_collisions(Collisions& found) const {
        const std::vector<CollisionShape> before = found.shapes;
        JPH::BodyIDVector ids;
        physics_.GetBodies(ids);
        std::ranges::sort(ids, {}, &JPH::BodyID::GetIndex);
        for (const JPH::BodyID id : ids) {
            const JPH::Body& body = *physics_.GetBodyLockInterfaceNoLock().TryGetBody(id);
            if (id.GetIndex() >= kFirstCopy || body.GetObjectLayer() == physics::kLayerThrough) {
                continue;
            }
            const ObjectId object{body.GetUserData()};
            const JPH::Quat turn = body.GetRotation();
            const auto sort =
                body.IsStatic() ? CollisionShape::Kind::Still : CollisionShape::Kind::Moving;
            const CollisionShape shape{
                .kind = object ? sort : CollisionShape::Kind::Ground,
                .id = object,
                .shape = make_shape_ref(body.GetShape()),
                .place =
                    {
                        .position = world::add_offset(
                            origin_, convert_from_jolt(body.GetCenterOfMassPosition())),
                        .orientation = convert_from_jolt(turn),
                    },
            };
            // Columns next to each other share their ground and still objects.
            if (std::ranges::none_of(before, [&](const CollisionShape& each) {
                    return each.kind == shape.kind && each.id == shape.id &&
                           (shape.id || each.shape == shape.shape);
                })) {
                found.shapes.push_back(shape);
            }
        }
        for (const MovingBody& body : bodies_.get_all()) {
            for (const Touch& touch : body.touches) {
                const float strength = convert_to_jolt(touch.impulse).Length();
                found.contacts.push_back({
                    .object = body.id,
                    .position = world::add_offset(body.position, touch.offset),
                    .normal = touch.impulse * (1.0F / std::max(strength, 1.0e-6F)),
                });
            }
        }
        found.shapes.append_range(queries_.get_hit_shapes());
        found.queries.append_range(queries_.get_made());
    }

    // Adds the bodies here that are near enough to `column` to touch something in it, or to
    // be found by the scripts there.
    void collect_copies(world::Sector column, std::vector<BodyCopy>& copies) const {
        constexpr float kReach = 24.0F; // metres
        constexpr float kWide = static_cast<float>(world::kSectorCells) * world::kCellSize;
        const world::Position corner = world::make_position(world::get_first_cell(column));
        const auto is_near = [](float value) { return value > -kReach && value < kWide + kReach; };
        for (const MovingBody& body : bodies_.get_all()) {
            const world::Vec3 at = world::get_offset(corner, body.position);
            if (body.description.is_solid && is_near(at.x) && is_near(at.z)) {
                copies.push_back(bodies_.copy(body));
            }
        }
    }

    // With `wakes`, bodies that sleep near a change wake up. A restored one must not.
    void set_surroundings(Surroundings nearby, bool wakes) {
        portals_ = std::move(nearby.portals);
        if (nearby.bodies == still_bodies_) {
            return;
        }
        const std::vector<StillBody> before =
            std::exchange(still_bodies_, std::move(nearby.bodies));
        std::vector<Extent> changed;
        const auto add_changed = [&](const std::vector<StillBody>& some,
                                     const std::vector<StillBody>& others) {
            for (const auto& [body, id] : std::views::zip(some, still_ids_)) {
                if (!std::ranges::contains(others, body)) {
                    const JPH::AABox bounds = physics_.GetBodyInterfaceNoLock()
                                                  .GetTransformedShape(id)
                                                  .GetWorldSpaceBounds();
                    changed.push_back({
                        .middle = world::add_offset(origin_, convert_from_jolt(bounds.GetCenter())),
                        .half = convert_from_jolt(bounds.GetExtent()),
                    });
                }
            }
        };
        add_changed(before, still_bodies_);
        update_still_bodies();
        add_changed(still_bodies_, before);
        if (wakes) {
            for (const Extent& each : changed) {
                bodies_.wake_around(each);
            }
        }
    }

    void update_still_bodies() {
        remove_bodies(still_ids_);
        std::uint32_t id = first_still_id_;
        for (const StillBody& body : still_bodies_) {
            still_ids_.push_back(add_body(
                make_shape(body.description.shape), world::get_offset(origin_, body.position), id++,
                body.orientation, body.id, body.description.friction, body.description.bounce));
        }
        physics_.OptimizeBroadPhase();
    }

    // Finds its body each time, because the list of them changes.
    class TurnBody final : public Body {
    public:
        TurnBody(Partition& partition, ObjectId id) : partition_(partition), id_(id) {}

        [[nodiscard]] ObjectId get_id() const {
            return id_;
        }

        [[nodiscard]] world::Position get_position() const override {
            const MovingBody& body = get();
            return body.wishes.position.value_or(body.position);
        }
        void set_position(const world::Position& position) override {
            get().wishes.position = position;
        }
        [[nodiscard]] world::Vec3 get_velocity() const override {
            const MovingBody& body = get();
            return body.wishes.velocity.value_or(partition_.bodies_.read(body).velocity);
        }
        void set_velocity(world::Vec3 velocity) override {
            get().wishes.velocity = velocity;
        }
        [[nodiscard]] world::Vec3 get_angular_velocity() const override {
            const MovingBody& body = get();
            return body.wishes.angular_velocity.value_or(
                partition_.bodies_.read(body).angular_velocity);
        }
        void set_angular_velocity(world::Vec3 velocity) override {
            get().wishes.angular_velocity = velocity;
        }
        void travel(const world::Position& position) override {
            get().wishes.destination = world::normalize(position);
        }
        [[nodiscard]] bool has_fallen() const override {
            return world::get_offset(partition_.origin_, get_position()).y < partition_.fall_limit_;
        }
        [[nodiscard]] const std::vector<Touch>& get_touches() const override {
            return get().touches;
        }
        [[nodiscard]] std::optional<CastHit> cast(const world::Position& from, world::Vec3 offset,
                                                  float radius, float lightest) const override {
            return partition_.queries_.cast(from, offset, radius, Queries::Targets::Solid, id_,
                                            lightest);
        }
        [[nodiscard]] std::optional<world::Position> find_ground(const world::Position& from,
                                                                 float reach) const override {
            return partition_.find_ground(from, reach);
        }
        [[nodiscard]] float measure_clear_distance(const world::Position& from, world::Vec3 offset,
                                                   float radius) const override {
            return partition_.measure_clear_distance(from, offset, radius);
        }
        [[nodiscard]] std::vector<ObjectId> find_hits(const Capsule& shape) const override {
            return partition_.queries_.find_touched(shape, get_position(), id_);
        }

    private:
        [[nodiscard]] const MovingBody& get() const {
            return std::as_const(partition_.bodies_).get(id_);
        }
        [[nodiscard]] MovingBody& get() {
            return partition_.bodies_.get(id_);
        }

        Partition& partition_;
        ObjectId id_;
    };

    // `copies` are the bodies beside this column. The turns see all bodies as they are now.
    void begin_tick(const std::vector<BodyCopy>& copies) {
        queries_.begin_tick();
        bodies_.set_copies(copies);
        for (MovingBody& body : bodies_.get_all()) {
            body.start = bodies_.get_middle(body);
            body.has_travelled = false;
            body.travel_exit.reset();
        }
    }

    [[nodiscard]] static bool is_put_elsewhere(const MovingBody& body, const ObjectInfo& object) {
        return body.wishes.position || object.position != body.position ||
               (!body.description.locks_rotation && object.orientation != body.orientation);
    }

    // Does what the turns asked of their own bodies. `object` is one of the bodies' own,
    // which the turns may also have put elsewhere or turned.
    void apply_wishes(MovingBody& body, const ObjectInfo& object) {
        if (is_put_elsewhere(body, object) || object.orientation != body.orientation) {
            bodies_.put(body, body.wishes.position.value_or(object.position), object.orientation);
        }
        if (body.wishes.velocity || body.wishes.angular_velocity) {
            const BodyStart now = bodies_.read(body);
            bodies_.set_velocities(body, body.wishes.velocity.value_or(now.velocity),
                                   body.wishes.angular_velocity.value_or(now.angular_velocity));
        }
    }

    // Call once the wishes and pushes are done. `inputs` are kept for the next tick.
    void finish_tick(const Inputs& inputs) {
        // A long tick is made in several steps, or bodies would sink into each other.
        constexpr float kLongestStep = 1.0F / 59.0F; // seconds
        Scratch& scratch = shared_.get_scratch();
        const int steps =
            std::max(static_cast<int>(std::ceil(shared_.tick_seconds / kLongestStep)), 1);
        physics_.Update(shared_.tick_seconds, steps, &scratch.temp_allocator, &scratch.jobs);
        queries_.finish_tick();
        bodies_.clear_copies();
        for (MovingBody& body : bodies_.get_all()) {
            body.touches.clear();
        }
        for (const TouchRecorder::Found& found : touches_.take()) {
            const auto body = std::ranges::find(bodies_.get_all(), found.body, &MovingBody::index);
            if (body != bodies_.get_all().end()) {
                body->touches.push_back(found.touch);
            }
        }
        for (MovingBody& body : bodies_.get_all()) {
            finish_travel(body);
            body.wishes = {};
            const BodyStart now = bodies_.read(body);
            body.position = now.position;
            body.orientation = now.orientation;
            const auto input = inputs.find({body.id.value});
            body.held_controls = input == inputs.end() ? std::vector<std::string>()
                                                       : get_held_controls(input->second);
        }
    }

    // Removes the bodies that ended the tick over another column.
    void take_transfers(std::vector<BodyTransfer>& transfers) {
        std::vector<ObjectId> left;
        for (MovingBody& body : bodies_.get_all()) {
            BodyStart now = bodies_.read(body);
            now.position = body.travel_exit.value_or(now.position);
            if (get_column(now.position) != column_) {
                transfers.push_back({
                    .id = body.id,
                    .description = body.description,
                    .start = now,
                    .held_controls = std::move(body.held_controls),
                    .touches = std::move(body.touches),
                    .travelled = body.travel_exit.has_value(),
                    .from_column = column_,
                });
                left.push_back(body.id);
            }
        }
        for (const ObjectId id : left) {
            bodies_.remove(id);
        }
    }

    void receive(BodyTransfer transfer) {
        MovingBody& body = bodies_.add(transfer.id, transfer.description, transfer.start);
        body.held_controls = std::move(transfer.held_controls);
        body.touches = std::move(transfer.touches);
        body.position = bodies_.read(body).position;
    }

    // The physics engine remembers from one tick to the next how bodies press on each other.
    // Without that, a pile would settle differently after it was restored.
    [[nodiscard]] record::Bytes save_contacts() const {
        if (bodies_.get_all().empty()) {
            return {};
        }
        JPH::StateRecorderImpl recorder;
        physics_.SaveState(recorder, kSavedState);
        return {.bytes = recorder.GetData()};
    }
    [[nodiscard]] bool restore_contacts(const record::Bytes& saved) {
        if (saved.bytes.empty()) {
            return true;
        }
        JPH::StateRecorderImpl recorder;
        recorder.WriteBytes(saved.bytes.data(), saved.bytes.size());
        return physics_.RestoreState(recorder) && !recorder.IsFailed();
    }

    // The chunks that a partition needs ground for, and what they are around.
    struct GroundChange {
        std::vector<GroundCenter> centers;
        std::set<std::int32_t> slots;
    };

    // Returns the ground that it needs, if that is not the ground it has.
    [[nodiscard]] std::optional<GroundChange> find_ground_change() {
        if (!shared_.has_sources()) {
            return std::nullopt;
        }
        std::vector<GroundCenter> centers;
        const auto add_center = [&](GroundCenter center) {
            if (!std::ranges::contains(centers, center)) {
                centers.push_back(center);
            }
        };
        for (const MovingBody& body : bodies_.get_all()) {
            add_center({.chunk = get_ground_chunk(body.position), .reach = kGroundChunks});
        }
        for (const auto& [id, chunk] : ground_users_) {
            add_center({.chunk = chunk, .reach = kObjectGroundChunks});
        }
        // The same centers need the same chunks, which is so in nearly every tick.
        if (centers == centers_) {
            return std::nullopt;
        }
        centers_ = centers;
        std::set<std::int32_t> slots = find_slots(column_, centers);
        if (slots == slots_) {
            return std::nullopt;
        }
        return GroundChange{.centers = std::move(centers), .slots = std::move(slots)};
    }

    [[nodiscard]] std::vector<world::Cell> get_chunks(const GroundChange& change) const {
        std::vector<world::Cell> chunks;
        chunks.reserve(change.slots.size());
        for (const std::int32_t slot : change.slots) {
            chunks.push_back(get_chunk_in_slot(column_, slot));
        }
        return chunks;
    }

    void replace_ground(GroundChange change) {
        remove_bodies(still_ids_);
        remove_bodies(ground_bodies_);
        release_shapes();
        slots_ = std::move(change.slots);
        lowest_ground_cell_ = std::numeric_limits<std::int32_t>::max();
        add_ground();
        add_placed(change.centers);
        update_still_bodies();
        update_fall_limit();
    }

    // Removes its ground, to have it made again when that has changed.
    void drop_ground() {
        remove_bodies(ground_bodies_);
        release_shapes();
        slots_.clear();
        groups_.clear();
        centers_.clear();
    }

    [[nodiscard]] world::Sector get_own_column() const {
        return column_;
    }

private:
    // Each chunk's body has an id made from its slot.
    void add_ground() {
        if (!shared_.ground_source) {
            return;
        }
        for (const std::int32_t slot : slots_) {
            const GroundShape& ground = shared_.use_ground(get_chunk_in_slot(column_, slot));
            if (ground.shape != nullptr) {
                lowest_ground_cell_ = std::min(lowest_ground_cell_, ground.corner.y);
                ground_bodies_.push_back(
                    add_body(ground.shape, get_corner(ground.corner),
                             first_ground_id_ + static_cast<std::uint32_t>(slot)));
            }
        }
    }

    // Groups get the ids after the ground's, in the order of their own.
    void add_placed(const std::vector<GroundCenter>& centers) {
        groups_.clear();
        first_still_id_ = first_ground_id_ + kSlots;
        if (!shared_.placed_source) {
            return;
        }
        std::vector<PlacedPieces::Group> found;
        for (const auto& [chunk, reach] : centers) {
            const auto low = -reach * world::kChunkCells;
            const auto high = (reach + 1) * world::kChunkCells;
            PlacedPieces placed = shared_.placed_source(chunk + world::Cell(low, 0, low),
                                                        chunk + world::Cell(high, 0, high));
            found.append_range(std::views::as_rvalue(placed.groups));
        }
        std::ranges::sort(found, {}, &PlacedPieces::Group::id);
        const auto repeats = std::ranges::unique(found, {}, &PlacedPieces::Group::id);
        found.erase(repeats.begin(), repeats.end());
        for (const PlacedPieces::Group& group : found) {
            add_group(group);
        }
    }

    void add_group(const PlacedPieces::Group& group) {
        groups_.push_back(group.id);
        const GroundShape& ground = shared_.use_group(group);
        if (ground.shape != nullptr) {
            lowest_ground_cell_ = std::min(lowest_ground_cell_, ground.corner.y);
            ground_bodies_.push_back(
                add_body(ground.shape, get_corner(ground.corner), first_still_id_));
        }
        first_still_id_ += 1;
    }

    // Call when the bodies of the ground are removed.
    void release_shapes() {
        for (const std::int32_t slot : slots_) {
            shared_.release_ground(get_chunk_in_slot(column_, slot));
        }
        for (const std::uint64_t group : groups_) {
            shared_.release_group(group);
        }
    }

    [[nodiscard]] world::Vec3 get_corner(world::Cell cell) const {
        return world::get_offset(origin_, world::make_position(cell));
    }

    JPH::BodyID add_body(const JPH::Shape* shape, world::Vec3 at, std::uint32_t id,
                         world::Orientation orientation = {}, ObjectId object = {},
                         float friction = kGroundFriction, float bounce = 0.0F) {
        if (id >= kFirstMoving) {
            throw std::runtime_error("a partition has too much ground");
        }
        JPH::BodyInterface& bodies = physics_.GetBodyInterfaceNoLock();
        JPH::BodyCreationSettings settings(shape, convert_to_jolt(at), convert_to_jolt(orientation),
                                           JPH::EMotionType::Static, physics::kLayerStill);
        settings.mUserData = object.value;
        settings.mFriction = friction;
        settings.mRestitution = bounce;
        settings.mEnhancedInternalEdgeRemoval = true;
        const JPH::Body* body = bodies.CreateBodyWithID(physics::make_body_id(id), settings);
        if (body == nullptr) {
            throw std::runtime_error("the physics engine refuses a body");
        }
        bodies.AddBody(body->GetID(), JPH::EActivation::DontActivate);
        return body->GetID();
    }

    void remove_bodies(std::vector<JPH::BodyID>& ids) {
        JPH::BodyInterface& bodies = physics_.GetBodyInterfaceNoLock();
        for (const JPH::BodyID body : ids) {
            bodies.RemoveBody(body);
            bodies.DestroyBody(body);
        }
        ids.clear();
    }

    void update_fall_limit() {
        const std::int32_t lowest = std::min(shared_.lowest_start_cell, lowest_ground_cell_);
        if (lowest != std::numeric_limits<std::int32_t>::max()) {
            fall_limit_ = get_corner({0, lowest, 0}).y - kFallDepth;
        }
    }

    // Moves the body if a script sent it somewhere, or if its middle passed through a portal
    // this tick.
    void finish_travel(MovingBody& body) {
        const BodyStart now = bodies_.read(body);
        if (body.wishes.destination) {
            bodies_.set_velocities(body, {}, {});
            put_at_exit(body, *body.wishes.destination, now.orientation);
            return;
        }
        if (portals_.empty()) {
            return;
        }
        const world::Position from = world::add_offset(origin_, body.start);
        const world::Position to = world::add_offset(origin_, bodies_.get_middle(body));
        const auto entered = std::ranges::find_if(portals_, [&](const world::Portal& portal) {
            return world::is_portal_crossed(portal, from, to);
        });
        if (entered == portals_.end()) {
            return;
        }
        bodies_.set_velocities(body, world::rotate_around_up(now.velocity, entered->turn),
                               world::rotate_around_up(now.angular_velocity, entered->turn));
        put_at_exit(body, world::get_exit_position(*entered, now.position),
                    world::rotate_around_up(now.orientation, entered->turn));
    }

    void put_at_exit(MovingBody& body, const world::Position& exit,
                     world::Orientation orientation) {
        body.has_travelled = true;
        // Another partition may be too far away for its numbers.
        if (get_column(exit) != column_) {
            body.travel_exit = exit;
            bodies_.put(body, body.position, orientation);
            return;
        }
        bodies_.put(body, exit, orientation);
    }

    static constexpr float kGroundFriction = 0.7F;
    static constexpr JPH::EStateRecorderState kSavedState =
        JPH::EStateRecorderState::Global | JPH::EStateRecorderState::Contacts;

    SharedShapes& shared_;
    world::Sector column_;
    world::Position origin_;
    physics::BroadPhaseLayers broad_phase_layers_;
    physics::LayerVsBroadPhase layer_vs_broad_phase_;
    physics::LayerVsLayer layer_vs_layer_;
    JPH::PhysicsSystem physics_;
    Queries queries_{physics_, origin_};
    TouchRecorder touches_;
    // Declared after physics_, which they live in.
    MovingBodies bodies_{physics_, origin_};
    // The objects with kNeedsGround, and the chunk that each is in.
    std::vector<std::pair<ObjectId, world::Cell>> ground_users_;
    // The chunks that have ground now, and what they were around when last looked at.
    std::set<std::int32_t> slots_;
    std::vector<GroundCenter> centers_;
    std::vector<JPH::BodyID> ground_bodies_;
    // In the order of their bodies' ids.
    std::vector<std::uint64_t> groups_;
    std::int32_t lowest_ground_cell_ = std::numeric_limits<std::int32_t>::max();
    // Of the objects nearby, as they were when the tick began.
    std::vector<world::Portal> portals_;
    std::vector<StillBody> still_bodies_;
    std::uint32_t first_ground_id_ = 0;
    std::uint32_t first_still_id_ = 0;
    std::vector<JPH::BodyID> still_ids_; // in the same order
    float fall_limit_ = -1.0e9F;
};

} // namespace sim
