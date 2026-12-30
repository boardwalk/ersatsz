#pragma once

#include "physics/layers.h"
#include "sim/body.h"
#include "sim/body_state.h"
#include "sim/capsule.h"
#include "sim/convert.h"
#include "sim/ground_slots.h"
#include "sim/nearby_characters.h"
#include "sim/queries.h"
#include "sim/shared_shapes.h"
#include "sim/surroundings.h"
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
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

// Bodies in one partition.
inline constexpr JPH::uint kMostBodies = 8192;

struct Character {
    ObjectId id;
    JPH::Ref<JPH::CharacterVirtual> body;
    Capsule shape; // of the body
    // The controls that its player held in the tick before.
    std::vector<std::string> held_controls;
    // Its position when the tick began.
    world::Vec3 start;
    // Set when a script sent it somewhere this tick.
    std::optional<world::Position> destination;
    // Set when it was sent somewhere or went through a portal this tick: the
    // portal's turn, and where it goes if that is over another column.
    std::optional<float> travel_turn;
    std::optional<world::Position> travel_exit;
};

// The state in Snapshot::Character, not copied.
struct CharacterState {
    ObjectId id;
    world::Sector column;
    const std::vector<std::string>* held_controls = nullptr;
    const JPH::CharacterVirtual* body = nullptr;
};

// A character on its way to another partition.
struct CharacterTransfer {
    ObjectId id;
    std::vector<std::string> held_controls;
    record::Bytes body;
    Capsule shape;
    world::Position position;
    bool travelled = false;
    world::Sector from_column;
};

// A character as it was when the tick began.
struct CharacterMotion {
    ObjectId id;
    world::Position feet;
    JPH::RefConst<JPH::Shape> shape;
};

// The characters in one column, and the ground near them and near the objects
// that need it.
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
        first_ground_id_ = id;
        first_solid_id_ = first_ground_id_ + kSlots;
        update_solid_bodies();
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
        return characters_.empty() && ground_users_.empty();
    }
    [[nodiscard]] const std::vector<Character>& get_characters() const {
        return characters_;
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

    Character& add_character(ObjectId id, world::Vec3 feet, const Capsule& shape) {
        const auto at = std::ranges::lower_bound(characters_, id, {}, &Character::id);
        Character& character = *characters_.insert(at, Character{});
        character.id = id;
        character.body =
            new JPH::CharacterVirtual(shared_.make_character_settings(id, make_body_shape(shape)),
                                      convert_to_jolt(feet), JPH::Quat::sIdentity(), &physics_);
        use_shape(character, shape);
        return character;
    }

    // It may not fit where the body is. Then the body gets out as it moves.
    void set_shape(ObjectId id, const Capsule& shape) {
        Character& character = get_character(id);
        if (character.shape == shape) {
            return;
        }
        character.body->SetShape(make_body_shape(shape), std::numeric_limits<float>::max(),
                                 physics_.GetDefaultBroadPhaseLayerFilter(physics::kLayerMoving),
                                 physics_.GetDefaultLayerFilter(physics::kLayerMoving), {}, {},
                                 shared_.get_scratch().temp_allocator);
        use_shape(character, shape);
    }

    // Returns false if the physics engine rejects it.
    [[nodiscard]] bool restore_character(const Snapshot::Character& saved, const Capsule& shape) {
        Character& character = add_character(saved.id, {}, shape);
        character.held_controls = saved.held_controls;
        return restore_body(*character.body, saved.body);
    }

    void receive_character(const CharacterTransfer& transfer, const world::Position& old_origin) {
        Character& character = add_character(transfer.id, {}, transfer.shape);
        character.held_controls = transfer.held_controls;
        static_cast<void>(restore_body(*character.body, transfer.body));
        if (transfer.travelled) {
            const world::Vec3 position = world::get_offset(origin_, transfer.position);
            character.body->SetPosition(convert_to_jolt(position));
        } else {
            // Exact, because origins are whole sectors apart.
            const world::Vec3 shift = world::get_offset(origin_, old_origin);
            character.body->SetPosition(character.body->GetPosition() + convert_to_jolt(shift));
        }
    }

    void remove_character(ObjectId id) {
        std::erase_if(characters_, [&](const Character& each) { return each.id == id; });
    }

    void clear() {
        characters_.clear();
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

    [[nodiscard]] const Character& get_character(ObjectId id) const {
        const auto at = std::ranges::lower_bound(characters_, id, {}, &Character::id);
        if (at == characters_.end() || at->id != id) {
            throw std::out_of_range("the partition does not have this character");
        }
        return *at;
    }
    [[nodiscard]] Character& get_character(ObjectId id) {
        return const_cast<Character&>(std::as_const(*this).get_character(id)); // NOLINT
    }

    // Leaves out the orientation, which only its object says.
    [[nodiscard]] BodyView get_view(const Character& character) const {
        const bool is_standing = is_on_ground(character);
        return {
            .feet = get_feet(character),
            .velocity = convert_from_jolt(character.body->GetLinearVelocity()),
            .orientation = {},
            .on_ground = is_standing,
            .ground_up = is_standing ? convert_from_jolt(get_ground_normal(character))
                                     : world::Vec3(0.0F, 1.0F, 0.0F),
            .shape = character.shape,
        };
    }

    [[nodiscard]] std::optional<float> measure_ground_below(const world::Position& from,
                                                            float reach) const {
        const std::optional<float> fraction =
            queries_.find_ray_hit(from, {0.0F, -reach, 0.0F}, Queries::Targets::Everything);
        return fraction ? std::optional(*fraction * reach) : std::nullopt;
    }

    // Finds what never moves straight below a position, within `reach`.
    [[nodiscard]] std::optional<world::Position> find_ground(const world::Position& from,
                                                             float reach) const {
        const std::optional<float> fraction =
            queries_.find_ray_hit(from, {0.0F, -reach, 0.0F}, Queries::Targets::Still);
        if (!fraction) {
            return std::nullopt;
        }
        return world::add_offset(from, {0.0F, -*fraction * reach, 0.0F});
    }

    [[nodiscard]] float measure_clear_distance(const world::Position& from, world::Vec3 offset,
                                               float radius) const {
        const float length =
            std::sqrt((offset.x * offset.x) + (offset.y * offset.y) + (offset.z * offset.z));
        if (length <= 0.0F) {
            return 0.0F;
        }
        const JPH::Ref<JPH::Shape> ball = new JPH::SphereShape(radius);
        const std::optional<Queries::StillHit> hit = queries_.find_still_hit(ball, from, offset);
        return hit ? hit->fraction * length : length;
    }

    // Portals stop it, because only bodies go through them.
    [[nodiscard]] std::optional<PathHit> find_path_hit(const world::Position& from,
                                                       world::Vec3 offset, float radius,
                                                       float body_radius,
                                                       ObjectId ignored) const override {
        const world::Position end = world::add_offset(from, offset);
        std::optional<float> stop;
        ObjectId stopped_by;
        for (const world::Portal& each : portals_) {
            if (const std::optional<float> share = world::find_portal_crossing(each, from, end)) {
                stop = std::min(*share, stop.value_or(1.0F));
            }
        }
        world::Vec3 way = offset * stop.value_or(1.0F);
        const JPH::Ref<JPH::Shape> ball = new JPH::SphereShape(radius);
        if (const auto still = queries_.find_still_hit(ball, from, way)) {
            stop = still->fraction;
            stopped_by = describe_body(still->body).second;
            way = way * still->fraction;
        }
        const float length = convert_to_jolt(way).Length();
        const JPH::Ref<JPH::Shape> body_ball = new JPH::SphereShape(body_radius);
        if (const std::optional<Queries::BodyHit> hit =
                queries_.find_body_hit(body_ball, from, way, nearby_bodies_, ignored)) {
            return PathHit{.distance = hit->fraction * length, .object = hit->body};
        }
        return stop ? std::optional(PathHit{.distance = length, .object = stopped_by})
                    : std::nullopt;
    }

    // Asks the physics engine for every body it has, so that nothing can be
    // forgotten. Those that nothing collides with are left out.
    void collect_collisions(Collisions& found) const {
        const std::vector<CollisionShape> before = found.shapes;
        JPH::BodyIDVector ids;
        physics_.GetBodies(ids);
        for (const JPH::BodyID id : ids) {
            const JPH::BodyLockRead lock(physics_.GetBodyLockInterfaceNoLock(), id);
            const JPH::Body& body = lock.GetBody();
            const auto [kind, object] = describe_body(id);
            const CollisionShape shape{
                .kind = kind,
                .id = object,
                .shape = make_shape_ref(body.GetShape()),
                .place = get_place(body.GetCenterOfMassTransform()),
            };
            // Columns next to each other share their ground and objects.
            if (std::ranges::none_of(before, [&](const CollisionShape& each) {
                    return each.kind == shape.kind && each.id == shape.id &&
                           (shape.id || each.shape == shape.shape);
                })) {
                found.shapes.push_back(shape);
            }
        }
        for (const Character& character : characters_) {
            if (!nearby_bodies_.contains(character.id)) {
                continue;
            }
            const JPH::CharacterVirtual& body = *character.body;
            found.shapes.push_back({
                .kind = CollisionShape::Kind::Character,
                .id = character.id,
                .shape = make_shape_ref(body.GetShape()),
                .place = get_place(body.GetCenterOfMassTransform()),
            });
            for (const JPH::CharacterContact& contact : character.body->GetActiveContacts()) {
                if (contact.mHadCollision) {
                    found.contacts.push_back({
                        .character = character.id,
                        .position =
                            world::add_offset(origin_, convert_from_jolt(contact.mPosition)),
                        .normal = convert_from_jolt(contact.mContactNormal),
                    });
                }
            }
        }
        found.shapes.append_range(queries_.get_hit_shapes());
        found.queries.append_range(queries_.get_made());
    }

    // Leaves out those that nothing touches.
    void collect_motions(std::vector<CharacterMotion>& motions) const {
        for (const Character& character : characters_) {
            if (character.shape.radius > 0.0F) {
                motions.push_back({
                    .id = character.id,
                    .feet = get_feet(character),
                    .shape = character.body->GetShape(),
                });
            }
        }
    }

    // Makes characters here collide with those in this column and the ones beside it.
    void set_nearby_characters(const std::vector<const CharacterMotion*>& motions) {
        nearby_characters_.characters.clear();
        std::map<ObjectId, JPH::Ref<JPH::CharacterVirtual>> bodies;
        for (const CharacterMotion* each : motions) {
            const CharacterMotion& other = *each;
            const JPH::Vec3 position = convert_to_jolt(world::get_offset(origin_, other.feet));
            const auto found = nearby_bodies_.find(other.id);
            JPH::Ref<JPH::CharacterVirtual> body;
            if (found != nearby_bodies_.end() && found->second->GetShape() == other.shape) {
                body = found->second;
            } else {
                body = new JPH::CharacterVirtual(
                    shared_.make_character_settings(other.id, other.shape), position,
                    JPH::Quat::sIdentity(), &physics_);
            }
            body->SetPosition(position);
            // They never have a velocity, so that nobody is pushed. Only an overlap moves them
            // apart.
            nearby_characters_.characters.push_back({
                .body = body.GetPtr(),
                .bounds = body->GetShape()->GetWorldSpaceBounds(
                    body->GetCenterOfMassTransform().ToMat44(), JPH::Vec3::sOne()),
            });
            bodies.emplace(other.id, std::move(body));
        }
        nearby_bodies_ = std::move(bodies);
        for (const Character& character : characters_) {
            character.body->SetCharacterVsCharacterCollision(&nearby_characters_);
        }
    }

    void set_surroundings(Surroundings nearby) {
        portals_ = std::move(nearby.portals);
        if (nearby.boxes != solid_boxes_) {
            solid_boxes_ = std::move(nearby.boxes);
            update_solid_bodies();
        }
    }

    void update_solid_bodies() {
        remove_bodies(solid_bodies_);
        std::uint32_t id = first_solid_id_;
        for (const SolidBox& box : solid_boxes_) {
            const JPH::Vec3 half = convert_to_jolt(box.box.size * 0.5F);
            // Jolt rounds the edges of a box by this much.
            const float rounding = std::min(JPH::cDefaultConvexRadius, half.ReduceMin());
            const JPH::Ref<JPH::Shape> shape = new JPH::BoxShape(half, rounding);
            const world::Vec3 middle = world::rotate(box.orientation, box.box.middle);
            solid_bodies_.push_back(add_body(
                shape, world::get_offset(origin_, box.position) + middle, id++, box.orientation));
        }
        put_bodies_in_order();
    }

    // If two bodies are hit at the same moment, Jolt uses the one that it finds first. That
    // depends on earlier changes, unless all bodies are taken out and added again.
    void put_bodies_in_order() {
        JPH::BodyInterface& bodies = physics_.GetBodyInterface();
        JPH::BodyIDVector ids;
        physics_.GetBodies(ids);
        std::ranges::sort(ids, {}, &JPH::BodyID::GetIndex);
        for (const JPH::BodyID id : ids) {
            bodies.RemoveBody(id);
        }
        for (const JPH::BodyID id : ids) {
            bodies.AddBody(id, JPH::EActivation::DontActivate);
        }
        physics_.OptimizeBroadPhase();
    }

    // Finds its character each time, because the list of them changes.
    class CharacterBody final : public Body {
    public:
        CharacterBody(Partition& partition, ObjectId id) : partition_(partition), id_(id) {}

        [[nodiscard]] ObjectId get_id() const {
            return id_;
        }

        [[nodiscard]] world::Position get_position() const override {
            return partition_.get_feet(get_character());
        }
        void set_position(const world::Position& position) override {
            JPH::CharacterVirtual& body = get_body();
            body.SetPosition(convert_to_jolt(world::get_offset(partition_.origin_, position)));
            // Finds out if it stands on something there.
            body.RefreshContacts(
                partition_.physics_.GetDefaultBroadPhaseLayerFilter(physics::kLayerMoving),
                partition_.physics_.GetDefaultLayerFilter(physics::kLayerMoving), {}, {},
                partition_.shared_.get_scratch().temp_allocator);
        }
        [[nodiscard]] world::Vec3 get_velocity() const override {
            return convert_from_jolt(get_character().body->GetLinearVelocity());
        }
        void set_velocity(world::Vec3 velocity) override {
            get_body().SetLinearVelocity(convert_to_jolt(velocity));
        }
        void travel(const world::Position& position) override {
            partition_.get_character(id_).destination = world::normalize(position);
        }
        [[nodiscard]] bool is_on_ground() const override {
            return Partition::is_on_ground(get_character());
        }
        [[nodiscard]] world::Vec3 get_ground_normal() const override {
            return convert_from_jolt(Partition::get_ground_normal(get_character()));
        }
        void move(world::Vec3 velocity, float gravity, float step_up) override {
            JPH::CharacterVirtual& body = get_body();
            const JPH::DefaultBroadPhaseLayerFilter broad_phase =
                partition_.physics_.GetDefaultBroadPhaseLayerFilter(physics::kLayerMoving);
            const JPH::DefaultObjectLayerFilter layers =
                partition_.physics_.GetDefaultLayerFilter(physics::kLayerMoving);
            body.SetLinearVelocity(convert_to_jolt(velocity));
            JPH::CharacterVirtual::ExtendedUpdateSettings settings;
            settings.mStickToFloorStepDown = JPH::Vec3::sZero(); // done by the script instead
            settings.mWalkStairsStepUp = JPH::Vec3(0.0F, step_up, 0.0F);
            body.ExtendedUpdate(partition_.shared_.tick_seconds, JPH::Vec3(0.0F, -gravity, 0.0F),
                                settings, broad_phase, layers, {}, {},
                                partition_.shared_.get_scratch().temp_allocator);
        }
        void stick_to_ground(float max_drop) override {
            const JPH::DefaultBroadPhaseLayerFilter broad_phase =
                partition_.physics_.GetDefaultBroadPhaseLayerFilter(physics::kLayerMoving);
            const JPH::DefaultObjectLayerFilter layers =
                partition_.physics_.GetDefaultLayerFilter(physics::kLayerMoving);
            get_body().StickToFloor(JPH::Vec3(0.0F, -max_drop, 0.0F), broad_phase, layers, {}, {},
                                    partition_.shared_.get_scratch().temp_allocator);
        }
        [[nodiscard]] bool has_fallen() const override {
            return get_character().body->GetPosition().GetY() < partition_.fall_limit_;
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
            return partition_.queries_.find_touched(shape, partition_.get_feet(get_character()),
                                                    partition_.collect_targets(), id_);
        }

    private:
        [[nodiscard]] const Character& get_character() const {
            return std::as_const(partition_).get_character(id_);
        }
        [[nodiscard]] JPH::CharacterVirtual& get_body() {
            return *partition_.get_character(id_).body;
        }

        Partition& partition_;
        ObjectId id_;
    };

    // Remembers where each character is before any of them moves.
    void begin_tick() {
        queries_.begin_tick();
        for (Character& character : characters_) {
            character.start = convert_from_jolt(character.body->GetPosition());
            character.travel_turn.reset();
        }
    }

    // Call once the scripts have moved the characters. `inputs` are kept for
    // the next tick.
    void finish_tick(const Inputs& inputs) {
        Scratch& scratch = shared_.get_scratch();
        physics_.Update(shared_.tick_seconds, 1, &scratch.temp_allocator, &scratch.jobs);
        queries_.finish_tick();
        for (Character& character : characters_) {
            finish_travel(character);
            const auto input = inputs.find({character.id.value});
            character.held_controls = input == inputs.end() ? std::vector<std::string>()
                                                            : get_held_controls(input->second);
        }
    }

    // Removes the characters that ended the tick over another column.
    void take_transfers(std::vector<CharacterTransfer>& transfers) {
        for (Character& character : characters_) {
            const world::Position position = character.travel_exit.value_or(get_feet(character));
            if (get_column(position) != column_) {
                transfers.push_back({
                    .id = character.id,
                    .held_controls = character.held_controls,
                    .body = save_body(*character.body),
                    .shape = character.shape,
                    .position = position,
                    .travelled = character.travel_exit.has_value(),
                    .from_column = column_,
                });
                character.body = nullptr;
            }
        }
        std::erase_if(characters_, [](const Character& each) { return each.body == nullptr; });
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
        for (const Character& character : characters_) {
            add_center({.chunk = get_ground_chunk(get_feet(character)), .reach = kGroundChunks});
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
        remove_bodies(solid_bodies_);
        remove_bodies(ground_bodies_);
        release_shapes();
        slots_ = std::move(change.slots);
        lowest_ground_cell_ = std::numeric_limits<std::int32_t>::max();
        add_ground();
        add_placed(change.centers);
        update_solid_bodies();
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
    // Everything nearby that an attack can hit.
    [[nodiscard]] std::vector<Queries::Target> collect_targets() const {
        std::vector<Queries::Target> targets;
        targets.reserve(nearby_bodies_.size() + solid_boxes_.size());
        for (const auto& [id, body] : nearby_bodies_) {
            targets.push_back({
                .id = id,
                .shape = body->GetShape(),
                .place = body->GetCenterOfMassTransform().ToMat44(),
            });
        }
        const JPH::BodyInterface& bodies = physics_.GetBodyInterfaceNoLock();
        for (const auto& [box, body] : std::views::zip(solid_boxes_, solid_bodies_)) {
            targets.push_back({
                .id = box.id,
                .shape = bodies.GetShape(body),
                .place = bodies.GetCenterOfMassTransform(body).ToMat44(),
            });
        }
        return targets;
    }

    [[nodiscard]] std::pair<CollisionShape::Kind, ObjectId> describe_body(JPH::BodyID body) const {
        const auto solid = std::ranges::find(solid_bodies_, body);
        if (solid == solid_bodies_.end()) {
            return {CollisionShape::Kind::Ground, ObjectId()};
        }
        const auto index = static_cast<std::size_t>(solid - solid_bodies_.begin());
        return {CollisionShape::Kind::Object, solid_boxes_[index].id};
    }

    [[nodiscard]] ShapePlace get_place(JPH::RMat44Arg transform) const {
        const JPH::Quat turn = transform.GetQuaternion();
        return {
            .position = world::add_offset(origin_, convert_from_jolt(transform.GetTranslation())),
            .quaternion = {turn.GetX(), turn.GetY(), turn.GetZ(), turn.GetW()},
        };
    }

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
        first_solid_id_ = first_ground_id_ + kSlots;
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
                add_body(ground.shape, get_corner(ground.corner), first_solid_id_));
        }
        first_solid_id_ += 1;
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

    [[nodiscard]] world::Position get_feet(const Character& character) const {
        return world::add_offset(origin_, convert_from_jolt(character.body->GetPosition()));
    }

    JPH::BodyID add_body(const JPH::Shape* shape, world::Vec3 at, std::uint32_t id,
                         world::Orientation orientation = {}) {
        JPH::BodyInterface& bodies = physics_.GetBodyInterface();
        const JPH::BodyCreationSettings settings(shape, convert_to_jolt(at),
                                                 convert_to_jolt(orientation),
                                                 JPH::EMotionType::Static, physics::kLayerStill);
        const JPH::Body* body = bodies.CreateBodyWithID(physics::make_body_id(id), settings);
        if (body == nullptr) {
            throw std::runtime_error("a partition has too much ground");
        }
        bodies.AddBody(body->GetID(), JPH::EActivation::DontActivate);
        return body->GetID();
    }

    void remove_bodies(std::vector<JPH::BodyID>& ids) {
        JPH::BodyInterface& bodies = physics_.GetBodyInterface();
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

    // Only contacts with the rounded bottom hold a body up.
    static void use_shape(Character& character, const Capsule& shape) {
        character.shape = shape;
        character.body->SetSupportingVolume(
            JPH::Plane(JPH::Vec3::sAxisY(), -std::min(shape.from.y, shape.to.y)));
    }

    [[nodiscard]] static bool is_on_ground(const Character& character) {
        return character.body->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
    }

    // Jolt also reports the ground as a wall that the character is wedged
    // against, or as an average of walls. Treat those as level ground.
    [[nodiscard]] static JPH::Vec3 get_ground_normal(const Character& character) {
        const JPH::Vec3 normal = character.body->GetGroundNormal();
        // Written so that a NaN counts as too steep.
        if (normal.GetY() >= character.body->GetCosMaxSlopeAngle()) {
            return normal;
        }
        return JPH::Vec3::sAxisY();
    }

    // Moves the character if a script sent it somewhere, or if its middle passed
    // through a portal this tick.
    void finish_travel(Character& character) const {
        character.travel_exit.reset();
        if (character.destination) {
            character.body->SetLinearVelocity(JPH::Vec3::sZero());
            put_at_exit(character, *character.destination, 0.0F);
            character.destination.reset();
            return;
        }
        if (portals_.empty()) {
            return;
        }
        const world::Vec3 lift = get_middle_height(character.shape);
        const world::Position old_feet = get_feet(character);
        const world::Position from = world::add_offset(origin_, character.start + lift);
        const world::Position to = world::add_offset(old_feet, lift);
        const auto entered = std::ranges::find_if(portals_, [&](const world::Portal& portal) {
            return world::is_portal_crossed(portal, from, to);
        });
        if (entered == portals_.end()) {
            return;
        }
        const world::Position exit = world::get_exit_position(*entered, old_feet);
        const world::Vec3 velocity = world::rotate_around_up(
            convert_from_jolt(character.body->GetLinearVelocity()), entered->turn);
        character.body->SetLinearVelocity(convert_to_jolt(velocity));
        put_at_exit(character, exit, entered->turn);
    }

    void put_at_exit(Character& character, const world::Position& exit, float turn) const {
        character.travel_turn = turn;
        if (get_column(exit) != column_) {
            character.travel_exit = exit;
            return;
        }
        character.body->SetPosition(convert_to_jolt(world::get_offset(origin_, exit)));
    }

    SharedShapes& shared_;
    world::Sector column_;
    world::Position origin_;
    physics::BroadPhaseLayers broad_phase_layers_;
    physics::LayerVsBroadPhase layer_vs_broad_phase_;
    physics::LayerVsLayer layer_vs_layer_;
    JPH::PhysicsSystem physics_;
    Queries queries_{physics_, origin_};
    // Lowest id first. Declared after physics_, which they live in.
    std::vector<Character> characters_;
    // The objects with kNeedsGround, and the chunk that each is in.
    std::vector<std::pair<ObjectId, world::Cell>> ground_users_;
    // Copies of the characters nearby, as they were when the tick began.
    std::map<ObjectId, JPH::Ref<JPH::CharacterVirtual>> nearby_bodies_;
    NearbyCharacters nearby_characters_;

    // The chunks that have ground now, and what they were around when last looked at.
    std::set<std::int32_t> slots_;
    std::vector<GroundCenter> centers_;
    std::vector<JPH::BodyID> ground_bodies_;
    // In the order of their bodies' ids.
    std::vector<std::uint64_t> groups_;
    std::int32_t lowest_ground_cell_ = std::numeric_limits<std::int32_t>::max();
    // Of the objects nearby, as they were when the tick began.
    std::vector<world::Portal> portals_;
    std::vector<SolidBox> solid_boxes_;
    std::uint32_t first_ground_id_ = 0;
    std::uint32_t first_solid_id_ = 0;
    std::vector<JPH::BodyID> solid_bodies_;
    float fall_limit_ = -1.0e9F;
};

} // namespace sim
