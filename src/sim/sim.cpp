
#include "sim/sim.h"

#include "sim/body.h"
#include "sim/encoding.h"
#include "sim/hash.h"
#include "sim/partition.h"
#include "sim/shared_shapes.h"
#include "sim/state_hash.h"

#include "logging/logging.h"
#include "work/work.h"

#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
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

const logging::Tag kLog("sim");

} // namespace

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
        std::optional<Partition::TurnBody>& turn_body = turn_bodies_.at(work::get_lane());
        if (turn_body && turn_body->get_id() == id) {
            return &*turn_body;
        }
        const auto column = column_of_body_.find(id);
        if (column == column_of_body_.end()) {
            return nullptr;
        }
        return &turn_body.emplace(*partitions_.at(column->second), id);
    }

    [[nodiscard]] const Solids* find_solids(ObjectId id, world::Sector over) const override {
        if (const auto column = column_of_body_.find(id); column != column_of_body_.end()) {
            return partitions_.at(column->second).get();
        }
        const auto partition = partitions_.find(over);
        return partition != partitions_.end() && partition->second->has_ground_user(id)
                   ? partition->second.get()
                   : nullptr;
    }

    [[nodiscard]] BodyView get_view(ObjectId id) const {
        const Partition& partition = get_partition_of(id);
        return partition.get_view(partition.get_bodies().get(id));
    }

    void restore_objects(const ObjectsState& state) {
        objects_.restore(state);
        update_surroundings();
    }

    void load_column(ColumnContents contents) {
        objects_.load_column(std::move(contents));
        update_surroundings();
    }

    // The new kinds may give other bodies.
    void use_kinds(SharedKinds kinds) {
        objects_.use_kinds(std::move(kinds));
        update_bodies();
        update_partitions();
        update_surroundings(true);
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
        if (column_of_body_.contains(id)) {
            throw std::invalid_argument("the character is already in the simulation");
        }
        const world::Position at = world::normalize(added.character.position);
        const world::Sector column = get_column(at);
        Partition& partition = open_partition(column);
        BodyStart start = make_start(added.character);
        start.velocity = {};
        start.angular_velocity = {};
        objects_.add_character(std::move(added));
        if (const std::optional<BodyDescription> description = objects_.find_moving_body(id)) {
            partition.get_bodies().add(id, *description, start);
            column_of_body_[id] = column;
        }
        update_surroundings();
    }

    CharacterObjects remove_character(ObjectId id) {
        if (!is_character(id)) {
            throw std::invalid_argument("the id is not a character's");
        }
        const world::Sector column = column_of_body_.at(id);
        MovingBodies& bodies = partitions_.at(column)->get_bodies();
        wake_around(column, bodies.measure(bodies.get(id)));
        bodies.remove(id);
        column_of_body_.erase(id);
        update_partitions();
        update_surroundings();
        return objects_.take_character(id);
    }

    // Each player's controls in this tick, and those held in the one before.
    [[nodiscard]] std::map<ObjectId, Controls> get_controls(const Inputs& inputs) const {
        std::map<ObjectId, Controls> controls;
        for (const auto& [column, partition] : partitions_) {
            for (const MovingBody& body : partition->get_bodies().get_all()) {
                if (!is_character(body.id)) {
                    continue;
                }
                const auto input = inputs.find({body.id.value});
                controls.emplace(body.id,
                                 Controls{
                                     .now = input != inputs.end() ? input->second : Input(),
                                     .held_before = body.held_controls,
                                 });
            }
        }
        return controls;
    }

    void step(const Inputs& inputs) {
        crossings_.clear();
        objects_.begin_tick();
        const std::map<world::Sector, std::vector<BodyCopy>> copies = find_copies();
        for (const auto& [column, partition] : partitions_) {
            partition->begin_tick(copies.at(column));
        }
        objects_.take_turns(tick_, get_controls(inputs));
        for (std::optional<Partition::TurnBody>& turn_body : turn_bodies_) {
            turn_body.reset();
        }
        objects_.end_tick();
        apply_wishes();
        finish_partitions(inputs);
        for (const auto& [column, partition] : partitions_) {
            for (const MovingBody& body : partition->get_bodies().get_all()) {
                if (body.has_travelled) {
                    // Something may lie against where it was.
                    Extent left = partition->get_bodies().measure(body);
                    left.middle = world::add_offset(partition->get_origin(), body.start);
                    wake_around(column, left);
                    objects_.count_travel(body.id);
                }
            }
        }
        // Ordered by old column and then id, so that every machine does the
        // same.
        std::vector<BodyTransfer> transfers;
        for (const auto& [column, partition] : partitions_) {
            partition->take_transfers(transfers);
        }
        for (BodyTransfer& transfer : transfers) {
            const world::Sector column = get_column(transfer.start.position);
            column_of_body_[transfer.id] = column;
            if (transfer.travelled) {
                crossings_.emplace_back(transfer.from_column, column);
            }
            open_partition(column).receive(std::move(transfer));
        }
        crossings_.append_range(objects_.get_crossings());
        for (const auto& [column, partition] : partitions_) {
            for (const MovingBody& body : partition->get_bodies().get_all()) {
                const BodyStart now = partition->get_bodies().read(body);
                objects_.update_motion(body.id, now.position, now.orientation, now.velocity,
                                       now.angular_velocity);
            }
        }
        update_bodies();
        update_partitions();
        update_surroundings(true);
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
        Collisions found;
        for (const auto& [column, partition] : partitions_) {
            partition->collect_collisions(found);
        }
        return found;
    }

    [[nodiscard]] const Partition& get_partition_of(ObjectId id) const {
        return *partitions_.at(column_of_body_.at(id));
    }

    [[nodiscard]] Snapshot save() const {
        Snapshot snapshot;
        snapshot.tick = tick_;
        snapshot.objects = objects_.save();
        for (const auto& [column, partition] : partitions_) {
            snapshot.bodies.append_range(save_bodies(column));
            if (record::Bytes contacts = partition->save_contacts(); !contacts.bytes.empty()) {
                snapshot.contacts.push_back({.column = column, .state = std::move(contacts)});
            }
        }
        std::ranges::sort(snapshot.bodies, {}, &Snapshot::Body::id);
        return snapshot;
    }

    [[nodiscard]] bool restore(const Snapshot& snapshot) {
        for (const auto& [column, partition] : partitions_) {
            partition->get_bodies().clear();
        }
        column_of_body_.clear();
        objects_.restore(snapshot.objects);
        bool restored = true;
        for (const Snapshot::Body& body : snapshot.bodies) {
            restored = restore_body(body, body.column) && restored;
        }
        for (const Snapshot::Contacts& contacts : snapshot.contacts) {
            restored = open_partition(contacts.column).restore_contacts(contacts.state) && restored;
        }
        update_partitions();
        update_surroundings();
        tick_ = snapshot.tick;
        return restored;
    }

    [[nodiscard]] std::vector<Snapshot::Body> save_bodies(world::Sector column) const {
        std::vector<Snapshot::Body> saved;
        const auto found = partitions_.find(column);
        if (found == partitions_.end()) {
            return saved;
        }
        const MovingBodies& bodies = found->second->get_bodies();
        for (const MovingBody& body : bodies.get_all()) {
            saved.push_back({
                .id = body.id,
                .column = column,
                .index = body.index,
                .held_controls = body.held_controls,
                .touches = body.touches,
                .state = bodies.save(body),
            });
        }
        return saved;
    }

    [[nodiscard]] record::Bytes save_contacts(world::Sector column) const {
        const auto found = partitions_.find(column);
        return found != partitions_.end() ? found->second->save_contacts() : record::Bytes();
    }

    // The object has to be there already. Returns false if the state is damaged.
    [[nodiscard]] bool restore_body(const Snapshot::Body& saved, world::Sector column) {
        const std::optional<BodyDescription> description = objects_.find_moving_body(saved.id);
        const std::optional<ObjectInfo> object = objects_.find_info(saved.id);
        if (!description || !object || saved.index < kFirstMoving || saved.index >= kFirstCopy) {
            return false;
        }
        MovingBodies& bodies = open_partition(column).get_bodies();
        MovingBody& body = bodies.add(saved.id, *description, make_start(*object), saved.index);
        body.held_controls = saved.held_controls;
        body.touches = saved.touches;
        column_of_body_[saved.id] = column;
        return bodies.restore(body, saved.state);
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
        return objects_.find_waking_columns();
    }

    [[nodiscard]] ColumnSnapshot save_column(world::Sector column) const {
        return {
            .objects = objects_.save_column(column),
            .bodies = save_bodies(column),
            .contacts = save_contacts(column),
        };
    }

    void clear_column(world::Sector column) {
        objects_.drop_column(column);
        if (const auto found = partitions_.find(column); found != partitions_.end()) {
            for (const MovingBody& body : found->second->get_bodies().get_all()) {
                column_of_body_.erase(body.id);
            }
            found->second->get_bodies().clear();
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
        for (const Snapshot::Body& body : saved.bodies) {
            if (const auto found = column_of_body_.find(body.id); found != column_of_body_.end()) {
                partitions_.at(found->second)->get_bodies().remove(body.id);
                column_of_body_.erase(found);
            }
        }
        objects_.restore_column(std::move(saved.objects));
        bool restored = true;
        for (const Snapshot::Body& body : saved.bodies) {
            restored = restore_body(body, column) && restored;
        }
        if (!saved.contacts.bytes.empty()) {
            restored = open_partition(column).restore_contacts(saved.contacts) && restored;
        }
        if (!restored) {
            logging::log_error(kLog, "the host sent a damaged column");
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
        if (const auto found = partitions_.find(column); found != partitions_.end()) {
            const MovingBodies& bodies = found->second->get_bodies();
            for (const MovingBody& body : bodies.get_all()) {
                hasher.add(body.id);
                hasher.add(body.index);
                hasher.add(body.held_controls);
                hasher.add(body.touches);
                bodies.add_to_hash(hasher, body);
            }
            hasher.add_bytes(found->second->save_contacts().bytes);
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

    [[nodiscard]] bool has_body(ObjectId id) const {
        return column_of_body_.contains(id);
    }

    [[nodiscard]] std::vector<CharacterId> get_characters() const {
        std::vector<CharacterId> ids;
        for (const auto& [id, column] : column_of_body_) {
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
            constexpr std::int32_t kMore = world::kChunkCells;
            const world::Area around{
                .low = {chunk.x - kMore, chunk.z - kMore},
                .size = {3 * kMore, 3 * kMore},
            };
            return std::ranges::any_of(
                areas, [&](const world::Area& area) { return is_overlapping(area, around); });
        };
        // Those partitions drop their ground, so that its shapes are made again.
        for (const auto& [column, partition] : partitions_) {
            if (std::ranges::any_of(partition->get_chunks(), is_changed)) {
                partition->drop_ground();
            }
        }
        shared_.drop_unused();
        update_surroundings();
        // Sleeping bodies there may have nothing under them now, or be inside something.
        for (const auto& [column, partition] : partitions_) {
            for (const MovingBody& body : partition->get_bodies().get_all()) {
                const world::Cell cell = world::get_cell(body.position);
                const world::Area over{.low = {cell.x - 2, cell.z - 2}, .size = {5, 5}};
                if (std::ranges::any_of(areas, [&](const world::Area& area) {
                        return is_overlapping(area, over);
                    })) {
                    partition->get_bodies().wake_around(partition->get_bodies().measure(body));
                }
            }
        }
    }

private:
    // Also in the columns beside, whose bodies can lie against one here.
    void wake_around(world::Sector column, const Extent& extent) {
        for (const world::Sector beside : world::get_columns_around(column)) {
            if (const auto found = partitions_.find(beside); found != partitions_.end()) {
                found->second->get_bodies().wake_around(extent);
            }
        }
    }

    [[nodiscard]] static BodyStart make_start(const auto& object) {
        return {
            .position = world::normalize(object.position),
            .orientation = object.orientation,
            .velocity = object.velocity,
            .angular_velocity = object.angular_velocity,
        };
    }

    // The bodies beside each partition that its own can touch, lowest id first.
    [[nodiscard]] std::map<world::Sector, std::vector<BodyCopy>> find_copies() const {
        std::map<world::Sector, std::vector<BodyCopy>> copies;
        for (const auto& [column, partition] : partitions_) {
            std::vector<BodyCopy>& nearby = copies[column];
            for (const world::Sector beside : world::get_columns_around(column)) {
                const auto found = partitions_.find(beside);
                if (beside != column && found != partitions_.end()) {
                    found->second->collect_copies(column, nearby);
                }
            }
            std::ranges::sort(nearby, {}, &BodyCopy::id);
        }
        return copies;
    }

    // Does what the turns asked of bodies, before the physics engine steps.
    void apply_wishes() {
        for (const auto& [column, partition] : partitions_) {
            for (MovingBody& body : partition->get_bodies().get_all()) {
                // One that a turn destroyed, or picked up, is gone when the tick ends.
                if (const std::optional<ObjectInfo> object = objects_.find_info(body.id);
                    object && !object->owner) {
                    if (Partition::is_put_elsewhere(body, *object)) {
                        wake_around(column, partition->get_bodies().measure(body));
                    }
                    partition->apply_wishes(body, *object);
                }
            }
        }
        for (const Objects::Push& push : objects_.take_pushes()) {
            if (const auto column = column_of_body_.find(push.id);
                column != column_of_body_.end()) {
                MovingBodies& bodies = partitions_.at(column->second)->get_bodies();
                bodies.push(bodies.get(push.id), push.impulse, push.at);
            }
        }
        const std::map<world::Sector, std::vector<BodyCopy>> copies = find_copies();
        for (const auto& [column, partition] : partitions_) {
            partition->get_bodies().update_copies(copies.at(column));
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

    // Gives a body to each awake object whose kind says one that can move.
    void update_bodies() {
        const std::vector<Objects::ObjectBody> bodies = objects_.find_moving_bodies();
        for (auto each = column_of_body_.begin(); each != column_of_body_.end();) {
            const auto get_id = [](const Objects::ObjectBody& body) { return body.object->id; };
            if (!is_character(each->first) &&
                !std::ranges::binary_search(bodies, each->first, {}, get_id)) {
                MovingBodies& all = partitions_.at(each->second)->get_bodies();
                wake_around(each->second, all.measure(all.get(each->first)));
                all.remove(each->first);
                each = column_of_body_.erase(each);
            } else {
                ++each;
            }
        }
        for (const Objects::ObjectBody& body : bodies) {
            const ObjectId id = body.object->id;
            if (const auto column = column_of_body_.find(id); column != column_of_body_.end()) {
                MovingBodies& all = partitions_.at(column->second)->get_bodies();
                MovingBody& known = all.get(id);
                if (known.description != body.description) {
                    wake_around(column->second, all.measure(known));
                    all.set_description(known, body.description);
                }
                continue;
            }
            const world::Sector column = get_column(body.object->position);
            open_partition(column).get_bodies().add(id, body.description, make_start(*body.object));
            column_of_body_[id] = column;
        }
    }

    // Keeps a partition for each column with a body or an object that needs
    // ground, and no others.
    void update_partitions() {
        for (const auto& [column, partition] : partitions_) {
            partition->clear_ground_users();
        }
        for (const auto& [id, place] : objects_.find_marked(kNeedsGround)) {
            open_partition(get_column(place)).add_ground_user(id, place);
        }
        std::erase_if(partitions_, [](const auto& each) { return each.second->is_empty(); });
    }

    // With `wakes`, bodies that sleep near something that changed wake up.
    void update_surroundings(bool wakes = false) {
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
            partition.set_surroundings(objects_.find_surroundings(partition.get_own_column()),
                                       wakes);
        });
    }

    SharedShapes shared_;
    Objects objects_;
    std::map<world::Sector, std::unique_ptr<Partition>> partitions_;
    // The body that the current turn of each thread asked for.
    std::array<std::optional<Partition::TurnBody>, work::kMaxLanes> turn_bodies_;
    std::map<ObjectId, world::Sector> column_of_body_;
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

const Objects& Simulation::get_objects() const {
    return state_->get_objects();
}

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

const std::vector<world::Portal>& Simulation::get_portals_near(ObjectId id) const {
    return state_->get_partition_of(id).get_portals();
}

void Simulation::reload_ground(const std::vector<world::Area>& areas) {
    state_->reload_ground(areas);
}

void Simulation::step(const Inputs& inputs) {
    state_->step(inputs);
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

bool Simulation::has_body(ObjectId id) const {
    return state_->has_body(id);
}

BodyView Simulation::get_body(ObjectId id) const {
    return state_->get_view(id);
}

std::uint32_t Simulation::count_travels(ObjectId id) const {
    const auto* count = std::get_if<double>(get_objects().get_value(id, kTravels));
    return count != nullptr && *count > 0.0 ? static_cast<std::uint32_t>(*count) : 0;
}

Collisions Simulation::get_collisions() const {
    return state_->get_collisions();
}

std::optional<float> Simulation::measure_ground_below(ObjectId id, const world::Position& from,
                                                      float reach) const {
    return state_->get_partition_of(id).measure_ground_below(id, from, reach);
}

float Simulation::measure_clear_distance(ObjectId id, const world::Position& from,
                                         world::Vec3 offset, float radius) const {
    return state_->get_partition_of(id).measure_clear_distance(from, offset, radius);
}

void Simulation::use_kinds(SharedKinds kinds) {
    state_->use_kinds(std::move(kinds));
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
    state_->get_objects().use_granted_ids();
}

void Simulation::grant_ids(world::Sector column, IdRange range) {
    state_->get_objects().grant_ids(column, range);
}

void Simulation::set_grant_callback(std::function<void(world::Sector, IdRange)> on_grant) {
    state_->get_objects().set_grant_callback(std::move(on_grant));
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

std::vector<std::pair<world::Sector, world::Sector>> Simulation::get_crossings() const {
    return state_->get_crossings();
}

} // namespace sim
