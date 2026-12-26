
#include "sim/sim.h"

#include "sim/body.h"
#include "sim/body_state.h"
#include "sim/convert.h"
#include "sim/encoding.h"
#include "sim/ground_slots.h"
#include "sim/hash.h"
#include "sim/hit_shapes.h"
#include "sim/nearby_characters.h"
#include "sim/queries.h"
#include "sim/shared_shapes.h"
#include "sim/state_hash.h"
#include "sim/surroundings.h"

#include "physics/layers.h"

#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <algorithm>
#include <bit>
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
#include <string_view>
#include <utility>
#include <vector>

namespace sim {

namespace {

// Bodies in one partition.
constexpr JPH::uint kMostBodies = 8192;

world::Sector get_column(world::Sector sector) {
    return {sector.x, 0, sector.z};
}

struct Character {
    CharacterId id = 0;
    JPH::Ref<JPH::CharacterVirtual> body;
    // The controls that its player held in the tick before.
    std::vector<std::string> held_controls;
    // Its position when the tick began.
    world::Vec3 start;
    // Set when a script sent it somewhere this tick.
    std::optional<world::Position> destination;
    // Set when it was sent somewhere or went through a portal this tick: the
    // portal's turn, and where it goes if that is over another column.
    std::optional<std::uint8_t> travel_turns;
    std::optional<world::Position> travel_exit;
};

// The state in Snapshot::Character, not copied.
struct CharacterState {
    CharacterId id = 0;
    world::Sector column;
    const std::vector<std::string>* held_controls = nullptr;
    const JPH::CharacterVirtual* body = nullptr;
};

// A character on its way to another partition.
struct CharacterTransfer {
    CharacterId id = 0;
    std::vector<std::string> held_controls;
    record::Bytes body;
    world::Position position;
    bool travelled = false;
    world::Sector from_column;
};

// A character as it was when the tick began.
struct CharacterMotion {
    CharacterId id = 0;
    world::Position feet;
    world::Vec3 velocity;
    std::optional<Capsule> capsule; // in place of the upright one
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
        finish_ground_change();
    }
    ~Partition() override = default;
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
    [[nodiscard]] std::vector<world::Cell> get_chunks() const {
        std::vector<world::Cell> chunks;
        chunks.reserve(slots_.size());
        for (const std::int32_t slot : slots_) {
            chunks.push_back(get_chunk_in_slot(column_, slot));
        }
        return chunks;
    }
    [[nodiscard]] const std::vector<std::uint64_t>& get_groups() const {
        return groups_;
    }

    Character& add_character(CharacterId id, world::Vec3 feet) {
        const auto at = std::ranges::lower_bound(characters_, id, {}, &Character::id);
        Character& character = *characters_.insert(at, Character{});
        character.id = id;
        character.body =
            new JPH::CharacterVirtual(shared_.make_character_settings(id), convert_to_jolt(feet),
                                      JPH::Quat::sIdentity(), &physics_);
        return character;
    }

    // Returns false if the physics engine rejects it.
    [[nodiscard]] bool restore_character(const Snapshot::Character& saved) {
        Character& character = add_character(saved.id, {});
        character.held_controls = saved.held_controls;
        return restore_body(*character.body, saved.body);
    }

    void receive_character(const CharacterTransfer& transfer, const world::Position& old_origin) {
        Character& character = add_character(transfer.id, {});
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

    void remove_character(CharacterId id) {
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

    [[nodiscard]] const Character& get_character(CharacterId id) const {
        const auto at = std::ranges::lower_bound(characters_, id, {}, &Character::id);
        if (at == characters_.end() || at->id != id) {
            throw std::out_of_range("the partition does not have this character");
        }
        return *at;
    }
    [[nodiscard]] Character& get_character(CharacterId id) {
        return const_cast<Character&>(std::as_const(*this).get_character(id)); // NOLINT
    }

    // Leaves out what only its object says: the facing and the modes.
    [[nodiscard]] CharacterView get_view(const Character& character) const {
        const bool is_standing = is_on_ground(character);
        return {
            .feet = get_feet(character),
            .velocity = convert_from_jolt(character.body->GetLinearVelocity()),
            .facing = {},
            .on_ground = is_standing,
            .ground_up = is_standing ? convert_from_jolt(get_ground_normal(character))
                                     : world::Vec3(0.0F, 1.0F, 0.0F),
            .modes = 0,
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
        return queries_.find_shape_hit(ball, from, offset, Queries::Targets::Still).value_or(1.0F) *
               length;
    }

    [[nodiscard]] world::Position move_ball(const world::Position& from, world::Vec3 offset,
                                            float radius) const {
        return queries_.move_ball(from, offset, radius);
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
        const JPH::Ref<JPH::Shape> ball = new JPH::SphereShape(radius);
        if (const auto still = queries_.find_shape_hit(ball, from, way, Queries::Targets::Still)) {
            stop = still;
            way = way * *still;
        }
        const float length = convert_to_jolt(way).Length();
        const JPH::Ref<JPH::Shape> body_ball = new JPH::SphereShape(body_radius);
        if (const std::optional<Queries::BodyHit> hit =
                queries_.find_body_hit(body_ball, from, way, nearby_bodies_, ignored)) {
            return PathHit{.distance = hit->fraction * length, .object = hit->body};
        }
        return stop ? std::optional(PathHit{.distance = length, .object = 0}) : std::nullopt;
    }

    // Asks the physics engine for every body it has, so that nothing can be
    // forgotten. Flying characters are left out: nothing collides with them.
    void collect_collisions(Collisions& found, const std::set<ObjectId>& flying) const {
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
                           (shape.id != 0 || each.shape == shape.shape);
                })) {
                found.shapes.push_back(shape);
            }
        }
        for (const Character& character : characters_) {
            if (flying.contains(character.id)) {
                continue;
            }
            const bool is_reshaped = nearby_characters_.reshaped.contains(character.body->GetID());
            const JPH::CharacterVirtual& body =
                is_reshaped ? *nearby_bodies_.at(character.id) : *character.body;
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
        found.queries.append_range(queries_.get_made());
    }

    void collect_motions(std::vector<CharacterMotion>& motions, const Objects& objects) const {
        for (const Character& character : characters_) {
            motions.push_back({
                .id = character.id,
                .feet = get_feet(character),
                .velocity = convert_from_jolt(character.body->GetLinearVelocity()),
                .capsule = read_capsule(objects, character.id, kBodyCapsule),
            });
        }
    }

    // Makes characters here collide with those in this column and the next
    // ones. With no `motions`, they do not collide.
    void set_nearby_characters(const std::vector<CharacterMotion>* motions) {
        nearby_characters_.characters.clear();
        std::map<CharacterId, JPH::Ref<JPH::CharacterVirtual>> bodies;
        nearby_characters_.reshaped.clear();
        for (const CharacterMotion& other :
             motions != nullptr ? *motions : std::vector<CharacterMotion>()) {
            const world::Sector sector = other.feet.sector;
            if (std::abs(sector.x - column_.x) > 1 || std::abs(sector.z - column_.z) > 1) {
                continue;
            }
            const JPH::Vec3 position = convert_to_jolt(world::get_offset(origin_, other.feet));
            const auto found = nearby_bodies_.find(other.id);
            JPH::Ref<JPH::CharacterVirtual> body;
            if (found != nearby_bodies_.end() && !other.capsule &&
                found->second->GetShape() == shared_.character_settings->mShape) {
                body = found->second;
            } else {
                body = new JPH::CharacterVirtual(
                    shared_.make_character_settings(other.id, other.capsule), position,
                    JPH::Quat::sIdentity(), &physics_);
            }
            if (other.capsule) {
                nearby_characters_.reshaped.insert(body->GetID());
            }
            body->SetPosition(position);
            body->SetLinearVelocity(convert_to_jolt(other.velocity));
            nearby_characters_.characters.push_back(body.GetPtr());
            bodies.emplace(other.id, std::move(body));
        }
        nearby_bodies_ = std::move(bodies);
        for (const Character& character : characters_) {
            character.body->SetCharacterVsCharacterCollision(
                motions != nullptr ? &nearby_characters_ : nullptr);
            character.body->SetListener(motions != nullptr ? &no_push_listener_ : nullptr);
        }
    }

    void set_surroundings(Surroundings nearby) {
        portals_ = std::move(nearby.portals);
        if (nearby.boxes != solid_boxes_) {
            solid_boxes_ = std::move(nearby.boxes);
            update_solid_bodies();
        }
    }

    // All bodies are always removed and added again with the same ids, so that
    // the physics state does not depend on what was there before.
    void update_solid_bodies() {
        remove_bodies(solid_bodies_);
        std::uint32_t id = first_solid_id_;
        for (const SolidBox& box : solid_boxes_) {
            const JPH::Vec3 half = convert_to_jolt(box.size * 0.5F);
            const JPH::Ref<JPH::Shape> shape = new JPH::BoxShape(half);
            solid_bodies_.push_back(add_body(
                shape, world::get_offset(origin_, box.corner) + convert_from_jolt(half), id++));
        }
        if (!solid_boxes_.empty()) {
            physics_.OptimizeBroadPhase();
        }
    }

    void update_hit_shapes(const Objects& objects) {
        hit_shapes_.clear();
        for (const Character& character : characters_) {
            if (const std::optional<Capsule> capsule =
                    read_capsule(objects, character.id, kHitCapsule)) {
                hit_shapes_.add(character.id, *capsule, character.body->GetPosition());
            }
        }
    }

    // Finds its character each time, because the list of them changes.
    class CharacterBody final : public Body {
    public:
        CharacterBody(Partition& partition, CharacterId id) : partition_(partition), id_(id) {}

        [[nodiscard]] CharacterId get_id() const {
            return id_;
        }

        [[nodiscard]] world::Position get_position() const override {
            return partition_.get_feet(get_character());
        }
        void set_position(const world::Position& position) override {
            get_body().SetPosition(
                convert_to_jolt(world::get_offset(partition_.origin_, position)));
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
            body.ExtendedUpdate(kTickSeconds, JPH::Vec3(0.0F, -gravity, 0.0F), settings,
                                broad_phase, layers, {}, {}, partition_.shared_.temp_allocator);
        }
        void stick_to_ground(float max_drop) override {
            const JPH::DefaultBroadPhaseLayerFilter broad_phase =
                partition_.physics_.GetDefaultBroadPhaseLayerFilter(physics::kLayerMoving);
            const JPH::DefaultObjectLayerFilter layers =
                partition_.physics_.GetDefaultLayerFilter(physics::kLayerMoving);
            get_body().StickToFloor(JPH::Vec3(0.0F, -max_drop, 0.0F), broad_phase, layers, {}, {},
                                    partition_.shared_.temp_allocator);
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
        [[nodiscard]] std::vector<ObjectId> find_hits() const override {
            return partition_.hit_shapes_.find_touched(id_, partition_.nearby_bodies_);
        }

    private:
        [[nodiscard]] const Character& get_character() const {
            return std::as_const(partition_).get_character(id_);
        }
        [[nodiscard]] JPH::CharacterVirtual& get_body() {
            return *partition_.get_character(id_).body;
        }

        Partition& partition_;
        CharacterId id_;
    };

    // Remembers where each character is before any of them moves.
    void begin_tick() {
        queries_.begin_tick();
        for (Character& character : characters_) {
            character.start = convert_from_jolt(character.body->GetPosition());
            character.travel_turns.reset();
        }
    }

    // Call once the scripts have moved the characters. `inputs` are kept for
    // the next tick.
    void finish_tick(const Inputs& inputs) {
        physics_.Update(kTickSeconds, 1, &shared_.temp_allocator, &shared_.jobs);
        queries_.finish_tick();
        for (Character& character : characters_) {
            finish_travel(character);
            const auto input = inputs.find(character.id);
            character.held_controls = input == inputs.end() ? std::vector<std::string>()
                                                            : get_held_controls(input->second);
        }
    }

    // Removes the characters that ended the tick over another column.
    void take_transfers(std::vector<CharacterTransfer>& transfers) {
        for (Character& character : characters_) {
            const world::Position position = character.travel_exit.value_or(get_feet(character));
            if (get_column(position.sector) != column_) {
                transfers.push_back({
                    .id = character.id,
                    .held_controls = character.held_controls,
                    .body = save_body(*character.body),
                    .position = position,
                    .travelled = character.travel_exit.has_value(),
                    .from_column = column_,
                });
                character.body = nullptr;
            }
        }
        std::erase_if(characters_, [](const Character& each) { return each.body == nullptr; });
    }

    void update_surroundings(bool force = false) {
        if (!shared_.has_sources()) {
            return;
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
        std::set<std::int32_t> slots = find_slots(column_, centers);
        if (slots == slots_ && !force) {
            return;
        }
        remove_bodies(solid_bodies_);
        remove_bodies(ground_bodies_);
        slots_ = std::move(slots);
        lowest_ground_cell_ = std::numeric_limits<std::int32_t>::max();
        add_ground();
        add_placed(centers);
        update_solid_bodies();
        finish_ground_change();
    }

private:
    [[nodiscard]] std::pair<CollisionShape::Kind, ObjectId> describe_body(JPH::BodyID body) const {
        if (const ObjectId id = hit_shapes_.find_object(body); id != 0) {
            return {CollisionShape::Kind::Hit, id};
        }
        const auto solid = std::ranges::find(solid_bodies_, body);
        if (solid == solid_bodies_.end()) {
            return {CollisionShape::Kind::Ground, 0};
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
            const GroundShape& ground = shared_.get_ground(get_chunk_in_slot(column_, slot));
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
        const GroundShape& ground = shared_.get_group(group);
        if (ground.shape != nullptr) {
            lowest_ground_cell_ = std::min(lowest_ground_cell_, ground.corner.y);
            ground_bodies_.push_back(
                add_body(ground.shape, get_corner(ground.corner), first_solid_id_));
        }
        first_solid_id_ += 1;
    }

    [[nodiscard]] world::Vec3 get_corner(world::Cell cell) const {
        return world::get_offset(origin_, world::make_position(cell));
    }

    [[nodiscard]] world::Position get_feet(const Character& character) const {
        return world::add_offset(origin_, convert_from_jolt(character.body->GetPosition()));
    }

    JPH::BodyID add_body(const JPH::Shape* shape, world::Vec3 at, std::uint32_t id) {
        JPH::BodyInterface& bodies = physics_.GetBodyInterface();
        const JPH::BodyCreationSettings settings(shape, convert_to_jolt(at), JPH::Quat::sIdentity(),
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

    void finish_ground_change() {
        physics_.OptimizeBroadPhase();
        const std::int32_t lowest = std::min(shared_.lowest_start_cell, lowest_ground_cell_);
        if (lowest != std::numeric_limits<std::int32_t>::max()) {
            fall_limit_ = get_corner({0, lowest, 0}).y - kFallDepth;
        }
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
            put_at_exit(character, *character.destination, 0);
            character.destination.reset();
            return;
        }
        if (portals_.empty()) {
            return;
        }
        const world::Vec3 lift(0.0F, kCharacterHalfHeight + kCharacterRadius, 0.0F);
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
        const world::Vec3 velocity = world::rotate_quarters(
            convert_from_jolt(character.body->GetLinearVelocity()), entered->quarter_turns);
        character.body->SetLinearVelocity(convert_to_jolt(velocity));
        put_at_exit(character, exit, entered->quarter_turns);
    }

    void put_at_exit(Character& character, const world::Position& exit,
                     std::uint8_t quarter_turns) const {
        character.travel_turns = quarter_turns;
        if (get_column(exit.sector) != column_) {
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
    std::map<CharacterId, JPH::Ref<JPH::CharacterVirtual>> nearby_bodies_;
    NearbyCharacters nearby_characters_;
    HitShapes hit_shapes_{physics_};
    NoPushListener no_push_listener_;

    // The chunks that have ground now.
    std::set<std::int32_t> slots_;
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

} // namespace

// A character with this value set to true is flying: nothing collides with
// it, and it does not count as standing.
constexpr std::string_view kFlyingName = "flying";
constexpr std::string_view kFallsName = "falls";

class Simulation::State final : public Bodies {
public:
    State(const std::vector<world::Piece>& pieces, GroundSource ground, PlacedSource nearby,
          Kinds kinds)
        : shared_(pieces, std::move(ground), std::move(nearby)), objects_(std::move(kinds)) {
        objects_.set_bodies(*this);
    }

    [[nodiscard]] Body* find_body(ObjectId id) override {
        // Scripts ask for the same body many times in a turn.
        if (turn_body_ && turn_body_->get_id() == id) {
            return &*turn_body_;
        }
        const auto column = column_of_character_.find(id);
        if (column == column_of_character_.end()) {
            return nullptr;
        }
        return &turn_body_.emplace(*partitions_.at(column->second), id);
    }

    [[nodiscard]] const Solids* find_solids(ObjectId id) const override {
        if (const auto column = column_of_character_.find(id);
            column != column_of_character_.end()) {
            return partitions_.at(column->second).get();
        }
        const auto user = std::ranges::find_if(
            partitions_, [&](const auto& each) { return each.second->has_ground_user(id); });
        return user != partitions_.end() ? user->second.get() : nullptr;
    }

    bool send_request(CharacterId id, std::string name, Values values) {
        return objects_.send_request(id, std::move(name), std::move(values));
    }

    [[nodiscard]] bool is_flying(ObjectId id) const {
        const Value* flying = objects_.get_value(id, kFlyingName);
        const bool* on = flying != nullptr ? std::get_if<bool>(flying) : nullptr;
        return on != nullptr && *on;
    }

    // Zero if the object has no such number.
    [[nodiscard]] std::uint32_t get_count(ObjectId id, std::string_view name) const {
        const Value* value = objects_.get_value(id, name);
        const double* count = value != nullptr ? std::get_if<double>(value) : nullptr;
        return count != nullptr && *count > 0.0 ? static_cast<std::uint32_t>(*count) : 0;
    }

    [[nodiscard]] CharacterView get_view(CharacterId id) const {
        CharacterView view = get_partition_of(id).get_view(get_character(id));
        const Value* facing = objects_.get_value(id, kFacing);
        const auto* way = facing != nullptr ? std::get_if<world::Vec3>(facing) : nullptr;
        view.facing = way != nullptr ? *way : world::Vec3(1.0F, 0.0F, 0.0F);
        if (is_flying(id)) {
            view.modes = kFlying;
            view.on_ground = false;
            view.ground_up = {0.0F, 1.0F, 0.0F};
        }
        return view;
    }

    void send_to_partition(const world::Position& position, std::string name, Values values) {
        objects_.send_to_partition(position, std::move(name), std::move(values));
    }

    void restore_objects(const ObjectsState& state) {
        objects_.restore(state);
        update_surroundings();
    }

    void set_storage(ColumnStorage& storage) {
        objects_.set_storage(storage);
    }

    void load_column(ColumnContents contents) {
        objects_.load_column(std::move(contents));
        update_surroundings();
    }

    [[nodiscard]] const Objects& get_objects() const {
        return objects_;
    }

    void add_character(CharacterObjects added) {
        const CharacterId id = added.character.id;
        if (!is_character(id)) {
            throw std::invalid_argument("the id is not a character's");
        }
        if (column_of_character_.contains(id)) {
            throw std::invalid_argument("the character is already in the simulation");
        }
        const world::Position at = world::normalize(added.character.position);
        const world::Sector column = get_column(at.sector);
        Partition& partition = open_partition(column);
        partition.add_character(id, world::get_offset(partition.get_origin(), at));
        column_of_character_[id] = column;
        objects_.add_character(std::move(added));
        update_surroundings();
    }

    CharacterObjects remove_character(CharacterId id) {
        if (!is_character(id)) {
            throw std::invalid_argument("the id is not a character's");
        }
        const world::Sector column = column_of_character_.at(id);
        partitions_.at(column)->remove_character(id);
        column_of_character_.erase(id);
        update_partitions();
        update_surroundings();
        return objects_.take_character(id);
    }

    void set_modes(CharacterId id, std::uint8_t modes) {
        objects_.set_object_value(id, kFlyingName, (modes & kFlying) != 0 ? Value(true) : Value());
    }

    void use_granted_ids() {
        objects_.use_granted_ids();
    }

    void grant_ids(world::Sector column, IdRange range) {
        objects_.grant_ids(column, range);
    }

    void set_grant_callback(std::function<void(world::Sector, IdRange)> on_grant) {
        objects_.set_grant_callback(std::move(on_grant));
    }

    // Each player's controls in this tick, and those held in the one before.
    [[nodiscard]] std::map<ObjectId, Controls> get_controls(const Inputs& inputs) const {
        std::map<ObjectId, Controls> controls;
        for (const auto& [column, partition] : partitions_) {
            for (const Character& character : partition->get_characters()) {
                if (is_character(character.id)) {
                    const auto input = inputs.find(character.id);
                    controls[character.id] = {
                        .now = input == inputs.end() ? Input{} : input->second,
                        .held_before = character.held_controls,
                    };
                }
            }
        }
        return controls;
    }

    void step(const Inputs& inputs, const Rules& rules) {
        std::vector<CharacterMotion> motions;
        if (rules.characters_collide) {
            for (const auto& [column, partition] : partitions_) {
                partition->collect_motions(motions, objects_);
            }
            std::erase_if(motions, [&](const CharacterMotion& each) { return is_flying(each.id); });
            std::ranges::sort(motions, {}, &CharacterMotion::id);
        }
        for (const auto& [column, partition] : partitions_) {
            partition->set_nearby_characters(rules.characters_collide ? &motions : nullptr);
        }
        crossings_.clear();
        objects_.begin_tick();
        for (const auto& [column, partition] : partitions_) {
            partition->begin_tick();
        }
        // The scripts move the bodies in their turns.
        objects_.take_turns(tick_, get_controls(inputs));
        turn_body_.reset();
        for (const auto& [column, partition] : partitions_) {
            partition->finish_tick(inputs);
        }
        objects_.end_tick();
        for (const auto& [column, partition] : partitions_) {
            for (const Character& character : partition->get_characters()) {
                if (character.travel_turns) {
                    objects_.apply_travel(character.id, *character.travel_turns);
                }
            }
        }
        // Ordered by old column and then id, so that every machine does the
        // same.
        std::vector<CharacterTransfer> transfers;
        for (const auto& [column, partition] : partitions_) {
            partition->take_transfers(transfers);
        }
        for (const CharacterTransfer& transfer : transfers) {
            const world::Position old_origin =
                world::make_position(world::get_first_cell(transfer.from_column));
            const world::Sector column = get_column(transfer.position.sector);
            open_partition(column).receive_character(transfer, old_origin);
            column_of_character_[transfer.id] = column;
            if (transfer.travelled) {
                crossings_.emplace_back(transfer.from_column, column);
            }
        }
        crossings_.append_range(objects_.get_crossings());
        for (const auto& [column, partition] : partitions_) {
            for (const Character& character : partition->get_characters()) {
                const CharacterView view = partition->get_view(character);
                objects_.update_motion(character.id, view.feet, view.velocity);
            }
        }
        update_walkers();
        update_partitions();
        update_surroundings();
        tick_ += 1;
    }

    [[nodiscard]] std::uint64_t get_tick() const {
        return tick_;
    }

    void set_tick(std::uint64_t tick) {
        tick_ = tick;
    }

    [[nodiscard]] Collisions get_collisions() const {
        std::set<ObjectId> flying;
        for (const auto& [id, column] : column_of_character_) {
            if (is_flying(id)) {
                flying.insert(id);
            }
        }
        Collisions found;
        for (const auto& [column, partition] : partitions_) {
            partition->collect_collisions(found, flying);
        }
        return found;
    }

    [[nodiscard]] const Partition& get_partition_of(CharacterId id) const {
        return *partitions_.at(column_of_character_.at(id));
    }

    [[nodiscard]] const Character& get_character(CharacterId id) const {
        return get_partition_of(id).get_character(id);
    }

    [[nodiscard]] Snapshot save() const {
        Snapshot snapshot;
        snapshot.tick = tick_;
        snapshot.objects = objects_.save();
        for (const auto& [column, partition] : partitions_) {
            snapshot.characters.append_range(save_characters(column));
        }
        std::ranges::sort(snapshot.characters, {}, &Snapshot::Character::id);
        return snapshot;
    }

    [[nodiscard]] bool restore(const Snapshot& snapshot) {
        for (const auto& [column, partition] : partitions_) {
            partition->clear();
        }
        column_of_character_.clear();
        objects_.restore(snapshot.objects);
        bool restored = true;
        for (const Snapshot::Character& character : snapshot.characters) {
            restored = open_partition(character.column).restore_character(character) && restored;
            column_of_character_[character.id] = character.column;
        }
        update_partitions();
        update_surroundings();
        tick_ = snapshot.tick;
        return restored;
    }

    // Lowest id first.
    [[nodiscard]] std::vector<const Character*> find_characters(world::Sector column) const {
        std::vector<const Character*> characters;
        if (const auto found = partitions_.find(column); found != partitions_.end()) {
            for (const Character& character : found->second->get_characters()) {
                characters.push_back(&character);
            }
        }
        std::ranges::sort(characters, {}, &Character::id);
        return characters;
    }

    [[nodiscard]] std::vector<Snapshot::Character> save_characters(world::Sector column) const {
        std::vector<Snapshot::Character> saved;
        for (const Character* character : find_characters(column)) {
            saved.push_back({
                .id = character->id,
                .column = column,
                .held_controls = character->held_controls,
                .body = save_body(*character->body),
            });
        }
        return saved;
    }

    [[nodiscard]] std::vector<world::Sector> get_occupied_columns() const {
        std::set<world::Sector> all;
        for (const world::Sector column : objects_.get_occupied_columns()) {
            all.insert(column);
        }
        for (const auto& [column, partition] : partitions_) {
            all.insert(column);
        }
        return {all.begin(), all.end()};
    }

    [[nodiscard]] std::vector<world::Sector> find_waking_columns() const {
        const std::set<world::Sector> awake = objects_.find_waking_columns();
        return {awake.begin(), awake.end()};
    }

    [[nodiscard]] ColumnSnapshot save_column(world::Sector column) const {
        return {
            .objects = objects_.save_column(column),
            .characters = save_characters(column),
        };
    }

    void clear_column(world::Sector column) {
        objects_.drop_column(column);
        if (const auto found = partitions_.find(column); found != partitions_.end()) {
            for (const Snapshot::Character& character : save_characters(column)) {
                found->second->remove_character(character.id);
                column_of_character_.erase(character.id);
            }
        }
    }

    void drop_column(world::Sector column) {
        clear_column(column);
        update_partitions();
        update_surroundings();
    }

    void restore_column(ColumnSnapshot saved) {
        const world::Sector column = saved.objects.column;
        clear_column(column);
        for (const Snapshot::Character& character : saved.characters) {
            if (const auto found = column_of_character_.find(character.id);
                found != column_of_character_.end()) {
                partitions_.at(found->second)->remove_character(character.id);
                column_of_character_.erase(found);
            }
        }
        objects_.restore_column(std::move(saved.objects));
        for (Snapshot::Character& character : saved.characters) {
            character.column = column;
            static_cast<void>(open_partition(column).restore_character(character));
            column_of_character_[character.id] = column;
        }
        update_partitions();
        update_surroundings();
    }

    [[nodiscard]] const std::vector<std::pair<world::Sector, world::Sector>>&
    get_crossings() const {
        return crossings_;
    }

    [[nodiscard]] std::uint64_t hash(world::Sector column) const {
        StateHasher hasher(column);
        objects_.add_column_to_hash(hasher, column);
        for (const Character* character : find_characters(column)) {
            CharacterState state{
                .id = character->id,
                .column = column,
                .held_controls = &character->held_controls,
                .body = character->body.GetPtr(),
            };
            describe_character(hasher, state);
        }
        return hasher.get_hash();
    }

    // Positions are relative to the first column.
    [[nodiscard]] std::uint64_t hash(const std::vector<world::Sector>& columns) const {
        Hasher hasher;
        hasher.add_number(tick_);
        for (const world::Sector column : columns) {
            hasher.add_number(column.x - columns.front().x);
            hasher.add_number(column.z - columns.front().z);
            hasher.add_number(hash(column));
        }
        return hasher.get_hash();
    }

    [[nodiscard]] std::uint64_t hash() const {
        return hash(get_occupied_columns());
    }

    [[nodiscard]] bool has_character(CharacterId id) const {
        return column_of_character_.contains(id);
    }

    [[nodiscard]] std::vector<CharacterId> get_characters() const {
        std::vector<CharacterId> ids;
        for (const auto& [id, column] : column_of_character_) {
            if (is_character(id)) {
                ids.push_back(id);
            }
        }
        return ids;
    }

    void reload_ground() {
        shared_.ground_shapes.clear();
        shared_.group_shapes.clear();
        update_surroundings(true);
    }

private:
    // Creates the partition if there is none.
    [[nodiscard]] Partition& open_partition(world::Sector column) {
        std::unique_ptr<Partition>& partition = partitions_[column];
        if (!partition) {
            partition = std::make_unique<Partition>(shared_, column);
        }
        return *partition;
    }

    // Gives a body to each awake object that walks, and to no other object.
    void update_walkers() {
        const std::vector<std::pair<ObjectId, world::Position>> walkers =
            objects_.find_marked(kWalks);
        const auto is_walker = [&](ObjectId id) {
            const auto found = std::ranges::lower_bound(
                walkers, id, {}, [](const auto& each) { return each.first; });
            return found != walkers.end() && found->first == id;
        };
        for (auto each = column_of_character_.begin(); each != column_of_character_.end();) {
            if (!is_character(each->first) && !is_walker(each->first)) {
                partitions_.at(each->second)->remove_character(each->first);
                each = column_of_character_.erase(each);
            } else {
                ++each;
            }
        }
        for (const auto& [id, place] : walkers) {
            if (!column_of_character_.contains(id)) {
                const world::Sector column = get_column(place.sector);
                Partition& partition = open_partition(column);
                partition.add_character(id, world::get_offset(partition.get_origin(), place));
                column_of_character_[id] = column;
            }
        }
    }

    // Keeps a partition for each column with a body or an object that needs
    // ground, and no others.
    void update_partitions() {
        for (const auto& [column, partition] : partitions_) {
            partition->clear_ground_users();
        }
        for (const auto& [id, place] : objects_.find_marked(kNeedsGround)) {
            open_partition(get_column(place.sector)).add_ground_user(id, place);
        }
        std::erase_if(partitions_, [](const auto& each) { return each.second->is_empty(); });
    }

    void update_surroundings(bool force = false) {
        if (shared_.has_sources()) {
            std::set<world::Cell> chunks;
            std::set<std::uint64_t> groups;
            for (const auto& [column, partition] : partitions_) {
                partition->update_surroundings(force);
                for (const world::Cell chunk : partition->get_chunks()) {
                    chunks.insert(chunk);
                }
                for (const std::uint64_t group : partition->get_groups()) {
                    groups.insert(group);
                }
            }
            std::erase_if(shared_.ground_shapes,
                          [&](const auto& each) { return !chunks.contains(each.first); });
            std::erase_if(shared_.group_shapes,
                          [&](const auto& each) { return !groups.contains(each.first); });
        }
        for (const auto& [column, partition] : partitions_) {
            partition->set_surroundings(objects_.find_surroundings(column));
            partition->update_hit_shapes(objects_);
        }
    }

    SharedShapes shared_;
    Objects objects_;
    std::map<world::Sector, std::unique_ptr<Partition>> partitions_;
    // The body that the current turn asked for.
    std::optional<Partition::CharacterBody> turn_body_;
    std::map<CharacterId, world::Sector> column_of_character_;
    std::uint64_t tick_ = 0;
    std::vector<std::pair<world::Sector, world::Sector>> crossings_;
};

Simulation::Simulation(const std::vector<world::Piece>& pieces, GroundSource ground_source,
                       PlacedSource placed_source, Kinds kinds)
    : state_(std::make_unique<State>(pieces, std::move(ground_source), std::move(placed_source),
                                     std::move(kinds))) {}
Simulation::~Simulation() = default;
Simulation::Simulation(Simulation&&) noexcept = default;
Simulation& Simulation::operator=(Simulation&&) noexcept = default;

void Simulation::restore_objects(const ObjectsState& state) {
    state_->restore_objects(state);
}

void Simulation::set_storage(ColumnStorage& storage) {
    state_->set_storage(storage);
}

void Simulation::load_column(ColumnContents contents) {
    state_->load_column(std::move(contents));
}

std::vector<ColumnContents> Simulation::get_column_contents() const {
    return state_->get_objects().get_column_contents();
}

bool Simulation::send_request(CharacterId id, std::string name, Values values) {
    return state_->send_request(id, std::move(name), std::move(values));
}

void Simulation::send_to_partition(const world::Position& position, std::string name,
                                   Values values) {
    state_->send_to_partition(position, std::move(name), std::move(values));
}

void Simulation::add_character(CharacterId id, const world::Position& position) {
    state_->add_character({.character = make_character(id, position), .held_objects = {}});
}

void Simulation::add_character(CharacterObjects added) {
    state_->add_character(std::move(added));
}

CharacterObjects Simulation::remove_character(CharacterId id) {
    return state_->remove_character(id);
}

void Simulation::set_modes(CharacterId id, std::uint8_t modes) {
    state_->set_modes(id, modes);
}

void Simulation::reload_ground() {
    state_->reload_ground();
}

void Simulation::step(const Inputs& inputs, const Rules& rules) {
    state_->step(inputs, rules);
}

void Simulation::set_tick(std::uint64_t tick) {
    state_->set_tick(tick);
}

std::uint64_t Simulation::get_tick() const {
    return state_->get_tick();
}

std::vector<CharacterId> Simulation::get_characters() const {
    return state_->get_characters();
}

bool Simulation::has_character(CharacterId id) const {
    return state_->has_character(id);
}

CharacterView Simulation::get_character(CharacterId id) const {
    return state_->get_view(id);
}

std::uint32_t Simulation::count_falls(CharacterId id) const {
    return state_->get_count(id, kFallsName);
}

std::uint32_t Simulation::count_travels(CharacterId id) const {
    return state_->get_count(id, kTravels);
}

std::vector<ObjectInfo> Simulation::get_held_objects(ObjectId holder) const {
    return state_->get_objects().get_held_objects(holder);
}

std::optional<ObjectId> Simulation::find_usable_object(CharacterId id) const {
    const Value* usable = get_value(id, "usable");
    const ObjectRef* object = usable != nullptr ? std::get_if<ObjectRef>(usable) : nullptr;
    return object != nullptr ? std::optional(object->id) : std::nullopt;
}

std::vector<world::Portal> Simulation::get_portals() const {
    return state_->get_objects().get_portals();
}

std::vector<Object> Simulation::copy_held_objects(ObjectId holder) const {
    return state_->get_objects().copy_held_objects(holder);
}

CharacterObjects Simulation::copy_character(CharacterId id) const {
    return state_->get_objects().copy_character(id);
}

std::vector<ObjectInfo> Simulation::get_objects() const {
    return state_->get_objects().get_objects();
}

const Value* Simulation::get_value(ObjectId id, std::string_view name) const {
    return state_->get_objects().get_value(id, name);
}

const Values* Simulation::get_values(ObjectId id) const {
    return state_->get_objects().get_values(id);
}

Collisions Simulation::get_collisions() const {
    return state_->get_collisions();
}

std::optional<float> Simulation::measure_ground_below(CharacterId id, const world::Position& from,
                                                      float reach) const {
    return state_->get_partition_of(id).measure_ground_below(from, reach);
}

float Simulation::measure_clear_distance(CharacterId id, const world::Position& from,
                                         world::Vec3 offset, float radius) const {
    return state_->get_partition_of(id).measure_clear_distance(from, offset, radius);
}

world::Position Simulation::move_ball(CharacterId id, const world::Position& from,
                                      world::Vec3 offset, float radius) const {
    return state_->get_partition_of(id).move_ball(from, offset, radius);
}

Snapshot Simulation::save() const {
    return state_->save();
}

bool Simulation::restore(const Snapshot& snapshot) {
    return state_->restore(snapshot);
}

std::uint64_t Simulation::hash() const {
    return state_->hash();
}

std::uint64_t Simulation::hash(const std::vector<world::Sector>& columns) const {
    return state_->hash(columns);
}

void Simulation::use_granted_ids() {
    state_->use_granted_ids();
}

void Simulation::grant_ids(world::Sector column, IdRange range) {
    state_->grant_ids(column, range);
}

void Simulation::set_grant_callback(std::function<void(world::Sector, IdRange)> on_grant) {
    state_->set_grant_callback(std::move(on_grant));
}

std::vector<world::Sector> Simulation::get_occupied_columns() const {
    return state_->get_occupied_columns();
}

std::vector<world::Sector> Simulation::find_waking_columns() const {
    return state_->find_waking_columns();
}

ColumnSnapshot Simulation::save_column(world::Sector column) const {
    return state_->save_column(column);
}

void Simulation::restore_column(ColumnSnapshot saved) {
    state_->restore_column(std::move(saved));
}

void Simulation::drop_column(world::Sector column) {
    state_->drop_column(column);
}

const std::vector<Message>& Simulation::get_world_messages() const {
    return state_->get_objects().get_world_messages();
}

std::vector<std::pair<world::Sector, world::Sector>> Simulation::get_crossings() const {
    return state_->get_crossings();
}

} // namespace sim
