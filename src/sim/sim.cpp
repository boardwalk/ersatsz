
#include "sim/sim.h"

#include "sim/body.h"
#include "sim/body_state.h"
#include "sim/convert.h"
#include "sim/encoding.h"
#include "sim/ground_slots.h"
#include "sim/hash.h"
#include "sim/nearby_characters.h"
#include "sim/partition.h"
#include "sim/queries.h"
#include "sim/shared_shapes.h"
#include "sim/state_hash.h"
#include "sim/surroundings.h"

#include "physics/layers.h"
#include "work/work.h"

#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <algorithm>
#include <array>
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

// A character with this value set to true is flying: nothing collides with
// it, and it does not count as standing.
constexpr std::string_view kFlyingName = "flying";
constexpr std::string_view kFallsName = "falls";

class Simulation::State final : public Bodies {
public:
    State(const std::vector<world::Piece>& pieces, GroundSource ground, PlacedSource nearby,
          Kinds kinds)
        : shared_(pieces, std::move(ground), std::move(nearby)), objects_(std::move(kinds)) {
        set_clock({});
        objects_.set_bodies(*this);
    }

    [[nodiscard]] Body* find_body(ObjectId id) override {
        // Scripts ask for the same body many times in a turn. Each thread that takes
        // turns remembers its own.
        std::optional<Partition::CharacterBody>& turn_body = turn_bodies_.at(work::get_lane());
        if (turn_body && turn_body->get_id() == id) {
            return &*turn_body;
        }
        const auto column = column_of_character_.find(id);
        if (column == column_of_character_.end()) {
            return nullptr;
        }
        return &turn_body.emplace(*partitions_.at(column->second), id);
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

    [[nodiscard]] CharacterView get_view(ObjectId id) const {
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

    void restore_objects(const ObjectsState& state) {
        objects_.restore(state);
        update_surroundings();
    }

    void load_column(ColumnContents contents) {
        objects_.load_column(std::move(contents));
        update_surroundings();
    }

    [[nodiscard]] const Objects& get_objects() const {
        return objects_;
    }
    [[nodiscard]] Objects& get_objects() {
        return objects_;
    }

    void add_character(CharacterObjects added) {
        const ObjectId id = added.character.id;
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

    CharacterObjects remove_character(ObjectId id) {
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

    void set_modes(ObjectId id, std::uint8_t modes) {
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
                    const auto input = inputs.find({character.id.value});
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
        set_nearby_characters(rules.characters_collide);
        crossings_.clear();
        objects_.begin_tick();
        for (const auto& [column, partition] : partitions_) {
            partition->begin_tick();
        }
        // The scripts move the bodies in their turns.
        objects_.take_turns(tick_, get_controls(inputs));
        for (std::optional<Partition::CharacterBody>& turn_body : turn_bodies_) {
            turn_body.reset();
        }
        finish_partitions(inputs);
        objects_.end_tick();
        for (const auto& [column, partition] : partitions_) {
            for (const Character& character : partition->get_characters()) {
                if (character.travel_turn) {
                    objects_.apply_travel(character.id, *character.travel_turn);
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
        tick_ = tick_ + 1;
    }

    void set_clock(const WorldClock& clock) {
        objects_.set_clock(clock);
        shared_.tick_seconds = static_cast<float>(clock.tick_rate.get_seconds());
    }

    [[nodiscard]] timing::Tick get_tick() const {
        return tick_;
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

    [[nodiscard]] const Partition& get_partition_of(ObjectId id) const {
        return *partitions_.at(column_of_character_.at(id));
    }

    [[nodiscard]] world::Sector get_character_column(ObjectId id) const {
        return column_of_character_.at(id);
    }

    [[nodiscard]] const Character& get_character(ObjectId id) const {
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
        hasher.add_number(tick_.value);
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

    [[nodiscard]] bool has_character(ObjectId id) const {
        return column_of_character_.contains(id);
    }

    [[nodiscard]] std::vector<CharacterId> get_characters() const {
        std::vector<CharacterId> ids;
        for (const auto& [id, column] : column_of_character_) {
            if (is_character(id)) {
                ids.push_back({id.value});
            }
        }
        return ids;
    }

    // Only the partitions with ground there are made again, so that the cost does
    // not grow with the world.
    void reload_ground(const std::vector<world::Area>& areas) {
        // A chunk more on every side, for ground that follows what is next to it.
        const auto is_changed = [&](world::Cell chunk) {
            return std::ranges::any_of(areas, [&](const world::Area& area) {
                return chunk.x + (2 * world::kChunkCells) > area.low.x &&
                       chunk.x - world::kChunkCells < area.low.x + area.size.x &&
                       chunk.z + (2 * world::kChunkCells) > area.low.z &&
                       chunk.z - world::kChunkCells < area.low.z + area.size.z;
            });
        };
        // Those partitions drop their ground, so that its shapes are made again.
        for (const auto& [column, partition] : partitions_) {
            if (std::ranges::any_of(partition->get_chunks(), is_changed)) {
                partition->drop_ground();
            }
        }
        shared_.drop_unused();
        update_surroundings();
    }

private:
    // Gives each partition the characters that its own can collide with, as they are now.
    void set_nearby_characters(bool collide) {
        std::vector<CharacterMotion> motions;
        // By the column that each is over, so that a partition only looks at those
        // nearby.
        std::map<world::Sector, std::vector<const CharacterMotion*>> motions_over;
        if (collide) {
            for (const auto& [column, partition] : partitions_) {
                partition->collect_motions(motions, objects_);
            }
            std::erase_if(motions, [&](const CharacterMotion& each) { return is_flying(each.id); });
            for (const CharacterMotion& each : motions) {
                motions_over[get_column(each.feet.sector)].push_back(&each);
            }
        }
        for (const auto& [column, partition] : partitions_) {
            std::vector<const CharacterMotion*> nearby;
            for (std::int32_t south = column.z - 1; south <= column.z + 1; ++south) {
                for (std::int32_t east = column.x - 1; east <= column.x + 1; ++east) {
                    if (const auto found = motions_over.find({east, 0, south});
                        found != motions_over.end()) {
                        nearby.append_range(found->second);
                    }
                }
            }
            std::ranges::sort(nearby, {}, &CharacterMotion::id);
            partition->set_nearby_characters(collide ? &nearby : nullptr);
        }
    }

    // With this many partitions or more, they finish their ticks on several threads.
    static constexpr std::size_t kThreadedPartitions = 16;

    // Each partition only changes what is its own.
    void finish_partitions(const Inputs& inputs) {
        run_for_each_partition([&](Partition& partition) { partition.finish_tick(inputs); });
    }

    // `job` may only change what is the partition's own.
    void run_for_each_partition(const std::function<void(Partition&)>& job) {
        if (partitions_.size() < kThreadedPartitions) {
            for (const auto& [column, partition] : partitions_) {
                job(*partition);
            }
            return;
        }
        std::vector<Partition*> all;
        all.reserve(partitions_.size());
        for (const auto& [column, partition] : partitions_) {
            all.push_back(partition.get());
        }
        work::run_for_each(all.size(), [&](std::size_t index) { job(*all[index]); });
    }

    // Makes the ground that the changes need and nobody has yet. Making a chunk's
    // shape is slow, so several threads share the work.
    void make_missing_ground(
        const std::vector<std::pair<Partition*, Partition::GroundChange>>& changes) {
        if (!shared_.ground_source) {
            return;
        }
        std::vector<world::Cell> missing;
        for (const auto& [partition, change] : changes) {
            for (const world::Cell chunk : partition->get_chunks(change)) {
                if (!shared_.ground_shapes.contains(chunk)) {
                    missing.push_back(chunk);
                }
            }
        }
        std::ranges::sort(missing);
        const auto repeats = std::ranges::unique(missing);
        missing.erase(repeats.begin(), repeats.end());
        std::vector<GroundShape> made(missing.size());
        work::run_for_each(missing.size(), [&](std::size_t index) {
            made[index] = shared_.make_ground(missing[index]);
        });
        for (auto&& [chunk, shape] : std::views::zip(missing, made)) {
            shared_.add_ground(chunk, std::move(shape));
        }
    }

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

    void update_surroundings() {
        if (shared_.has_sources()) {
            std::vector<std::pair<Partition*, Partition::GroundChange>> changes;
            for (const auto& [column, partition] : partitions_) {
                if (std::optional<Partition::GroundChange> change =
                        partition->find_ground_change()) {
                    changes.emplace_back(partition.get(), std::move(*change));
                }
            }
            make_missing_ground(changes);
            for (auto& [partition, change] : changes) {
                partition->replace_ground(std::move(change));
            }
            shared_.drop_unused();
        }
        // Each partition reads the objects, which do not change meanwhile.
        run_for_each_partition([&](Partition& partition) {
            partition.set_surroundings(objects_.find_surroundings(partition.get_own_column()));
        });
    }

    SharedShapes shared_;
    Objects objects_;
    std::map<world::Sector, std::unique_ptr<Partition>> partitions_;
    // The body that the current turn of each thread asked for.
    std::array<std::optional<Partition::CharacterBody>, work::kMaxLanes> turn_bodies_;
    std::map<ObjectId, world::Sector> column_of_character_;
    timing::Tick tick_;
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
    state_->get_objects().set_storage(storage);
}

void Simulation::load_column(ColumnContents contents) {
    state_->load_column(std::move(contents));
}

ObjectId Simulation::take_object_id() {
    return state_->get_objects().take_id();
}

std::vector<ColumnContents> Simulation::get_column_contents() const {
    return state_->get_objects().get_column_contents();
}

bool Simulation::send_request(CharacterId id, std::string name, Values values) {
    return state_->get_objects().send_request(id, std::move(name), std::move(values));
}

void Simulation::send_to_partition(const world::Position& position, std::string name,
                                   Values values) {
    state_->get_objects().send_to_partition(position, std::move(name), std::move(values));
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

world::Position Simulation::get_character_feet(ObjectId id) const {
    return state_->get_partition_of(id).get_view(state_->get_character(id)).feet;
}

world::Sector Simulation::get_character_column(ObjectId id) const {
    return state_->get_character_column(id);
}

const std::vector<world::Portal>& Simulation::get_portals_near(ObjectId id) const {
    return state_->get_partition_of(id).get_portals();
}

void Simulation::reload_ground(const std::vector<world::Area>& areas) {
    state_->reload_ground(areas);
}

void Simulation::step(const Inputs& inputs, const Rules& rules) {
    state_->step(inputs, rules);
}

void Simulation::set_clock(const WorldClock& clock) {
    state_->set_clock(clock);
}

const WorldClock& Simulation::get_clock() const {
    return state_->get_objects().get_clock();
}

timing::TickRate Simulation::get_tick_rate() const {
    return get_clock().tick_rate;
}

double Simulation::get_world_time() const {
    return get_clock().get_time(get_tick());
}

timing::Tick Simulation::get_tick() const {
    return state_->get_tick();
}

std::vector<CharacterId> Simulation::get_characters() const {
    return state_->get_characters();
}

bool Simulation::has_character(ObjectId id) const {
    return state_->has_character(id);
}

CharacterView Simulation::get_character(ObjectId id) const {
    return state_->get_view(id);
}

std::uint32_t Simulation::count_falls(ObjectId id) const {
    return state_->get_count(id, kFallsName);
}

std::uint32_t Simulation::count_travels(ObjectId id) const {
    return state_->get_count(id, kTravels);
}

std::vector<ObjectInfo> Simulation::get_held_objects(ObjectId holder) const {
    return state_->get_objects().get_held_objects(holder);
}

std::optional<ObjectId> Simulation::find_usable_object(ObjectId id) const {
    const Value* usable = get_value(id, "usable");
    const ObjectId* object = usable != nullptr ? std::get_if<ObjectId>(usable) : nullptr;
    return object != nullptr ? std::optional(*object) : std::nullopt;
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

std::optional<float> Simulation::measure_ground_below(ObjectId id, const world::Position& from,
                                                      float reach) const {
    return state_->get_partition_of(id).measure_ground_below(from, reach);
}

float Simulation::measure_clear_distance(ObjectId id, const world::Position& from,
                                         world::Vec3 offset, float radius) const {
    return state_->get_partition_of(id).measure_clear_distance(from, offset, radius);
}

void Simulation::use_kinds(SharedKinds kinds) {
    state_->get_objects().use_kinds(std::move(kinds));
}

const SharedKinds& Simulation::get_kinds() const {
    return state_->get_objects().get_kinds();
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
