#include "sim/objects.h"

#include "sim/encoding.h"
#include "sim/object_turn.h"
#include "sim/sim.h"
#include "sim/state_hash.h"
#include "sim/surroundings.h"
#include "work/work.h"
#include "world/level.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>

namespace sim {

ObjectsState unload_columns(ObjectsState state) {
    IdAllocator allocator;
    allocator.restore(state.next_id, std::move(state.free_ids));
    for (const ColumnState& column : state.columns) {
        allocator.release(column.ids);
    }
    state.objects.clear();
    state.columns.clear();
    state.object_messages.clear();
    state.next_id = allocator.get_next();
    state.free_ids = allocator.get_free();
    return state;
}

Objects::Objects(Kinds kinds)
    : kinds_(std::make_shared<Kinds>(std::move(kinds))), own_storage_(make_memory_storage()),
      storage_(own_storage_.get()) {}

Objects::~Objects() = default;

void Objects::set_storage(ColumnStorage& storage) {
    storage_ = &storage;
}

void Objects::set_bodies(Bodies& bodies) {
    bodies_ = &bodies;
}

ColumnContents Objects::copy_contents(world::Sector column) const {
    ColumnContents contents{.column = column, .values = {}, .objects = {}};
    const auto found = columns_.find(column);
    if (found == columns_.end()) {
        return contents;
    }
    contents.values = found->second.values;
    for (const Object& object : found->second.objects) {
        if (is_character(object.id)) {
            continue;
        }
        contents.objects.push_back(object);
        contents.objects.append_range(std::views::as_rvalue(copy_held_objects(object.id)));
    }
    std::ranges::sort(contents.objects, {}, &Object::id);
    return contents;
}

std::vector<ColumnContents> Objects::get_column_contents() const {
    std::vector<ColumnContents> contents;
    for (const auto& [column, each] : columns_) {
        ColumnContents copied = copy_contents(column);
        if (!copied.values.empty() || !copied.objects.empty()) {
            contents.push_back(std::move(copied));
        }
    }
    return contents;
}

void Objects::use_granted_ids() {
    uses_granted_ids_ = true;
}

void Objects::grant_ids(world::Sector column, IdRange range) {
    columns_[column].ids.add(range);
}

void Objects::set_grant_callback(std::function<void(world::Sector, IdRange)> on_grant) {
    on_grant_ = std::move(on_grant);
}

ObjectId Objects::take_id() {
    const IdRange range = allocator_.allocate();
    allocator_.release({{.first = range.first + 1, .end = range.end}});
    return range.first;
}

std::set<world::Sector> Objects::find_waking_columns() const {
    std::set<world::Sector> awake;
    // Characters have the lowest ids.
    for (const auto& [id, center] : column_of_object_) {
        if (!is_character(id)) {
            break;
        }
        for (std::int32_t south = -1; south <= 1; ++south) {
            for (std::int32_t east = -1; east <= 1; ++east) {
                awake.insert({center.x + east, 0, center.z + south});
            }
        }
    }
    for (const ColumnMessage& message : column_messages_) {
        awake.insert(message.column);
    }
    return awake;
}

std::vector<world::Sector> Objects::get_occupied_columns() const {
    std::set<world::Sector> all;
    for (const auto& [column, each] : columns_) {
        all.insert(column);
    }
    for (const ColumnMessage& message : column_messages_) {
        all.insert(message.column);
    }
    return {all.begin(), all.end()};
}

ObjectId Objects::find_top_holder(ObjectId id) const {
    for (std::size_t steps = 0; steps <= holders_.size(); ++steps) {
        const auto holder = holders_.find(id);
        if (holder == holders_.end()) {
            return id;
        }
        id = holder->second;
    }
    return {};
}

bool Objects::is_over(ObjectId id, world::Sector column) const {
    const auto found = column_of_object_.find(find_top_holder(id));
    return found != column_of_object_.end() && found->second == column;
}

std::optional<world::Sector> Objects::find_column(ObjectId id) const {
    const Object* found = find_object(id);
    const world::Position* position = found != nullptr ? find_position(*found) : nullptr;
    return position != nullptr ? std::optional(get_column(*position)) : std::nullopt;
}

namespace {

bool is_same_or_beside(world::Sector column, world::Sector other) {
    return std::abs(column.x - other.x) <= 1 && std::abs(column.z - other.z) <= 1;
}

} // namespace

bool Objects::is_within_reach(world::Sector column, ObjectId id) const {
    const std::optional<world::Sector> found = find_column(id);
    return found && is_same_or_beside(column, *found);
}

Objects::ColumnView Objects::find_column_state(world::Sector column) const {
    static const Values kNoValues;
    ColumnView view{
        .column = column,
        .values = &kNoValues,
        .ids = {},
        .objects = {},
        .object_messages = {},
        .column_messages = {},
    };
    if (const auto found = columns_.find(column); found != columns_.end()) {
        view.values = &found->second.values;
        view.ids = found->second.ids.get_ranges();
        for (const Object& object : found->second.objects) {
            view.objects.push_back(&object);
            find_held_objects(object.id, view.objects);
        }
    }
    std::ranges::sort(view.objects, {}, &Object::id);
    for (const ObjectMessage& message : object_messages_) {
        if (is_over(message.to, column)) {
            view.object_messages.push_back(&message);
        }
    }
    for (const ColumnMessage& message : column_messages_) {
        if (message.column == column) {
            view.column_messages.push_back(&message.message);
        }
    }
    return view;
}

ColumnObjects Objects::save_column(world::Sector column) const {
    ColumnView view = find_column_state(column);
    const auto copy = [](const auto* each) { return *each; };
    return {
        .column = column,
        .values = *view.values,
        .ids = std::move(view.ids),
        .objects = view.objects | std::views::transform(copy) | std::ranges::to<std::vector>(),
        .object_messages =
            view.object_messages | std::views::transform(copy) | std::ranges::to<std::vector>(),
        .column_messages =
            view.column_messages | std::views::transform(copy) | std::ranges::to<std::vector>(),
    };
}

void Objects::add_column_to_hash(StateHasher& hasher, world::Sector column) const {
    ColumnView view = find_column_state(column);
    describe_column(hasher, view);
}

void Objects::drop_column(world::Sector column) {
    std::erase_if(object_messages_,
                  [&](const ObjectMessage& message) { return is_over(message.to, column); });
    std::erase_if(column_messages_,
                  [&](const ColumnMessage& message) { return message.column == column; });
    if (const auto found = columns_.find(column); found != columns_.end()) {
        for (const Object& object : found->second.objects) {
            static_cast<void>(take_held_objects(object.id));
            column_of_object_.erase(object.id);
        }
        columns_.erase(found);
    }
    awake_.erase(column);
}

void Objects::restore_column(ColumnObjects saved) {
    drop_column(saved.column);
    // An object that came from another column is still there, with what it
    // held then.
    for (const Object& each : saved.objects) {
        destroy(each.id);
    }
    Column& restored = columns_[saved.column];
    restored.values = std::move(saved.values);
    // Only awake columns have ids.
    if (!saved.ids.empty()) {
        awake_.insert(saved.column);
    }
    restored.ids.restore(std::move(saved.ids));
    for (Object& each : saved.objects) {
        if (!each.owner) {
            each.position = world::normalize(each.position);
            if (get_column(each.position) != saved.column) {
                continue;
            }
        }
        insert(std::move(each));
    }
    remove_cycles();
    object_messages_.append_range(std::views::as_rvalue(saved.object_messages));
    for (Message& message : saved.column_messages) {
        column_messages_.push_back({.column = saved.column, .message = std::move(message)});
    }
}

void Objects::unload_column(world::Sector column) {
    ColumnContents contents = copy_contents(column);
    for (const Object& each : contents.objects) {
        column_of_object_.erase(each.id);
        holders_.erase(each.id);
        held_.erase(each.id);
    }
    allocator_.release(columns_.at(column).ids.take_all());
    columns_.erase(column);
    const bool was_awake = awake_.contains(column);
    if (was_awake || !contents.objects.empty()) {
        storage_->save(std::move(contents), was_awake);
    }
}

void Objects::load_column(ColumnContents contents) {
    // The contents may come from a damaged save, so check that each object
    // belongs here and is new.
    std::map<ObjectId, const Object*> new_objects;
    for (const Object& each : contents.objects) {
        if (find_object(each.id) == nullptr && !is_character(each.id)) {
            new_objects.emplace(each.id, &each);
        }
    }
    const auto belongs_here = [&](const Object* each) {
        for (std::size_t steps = 0; steps <= new_objects.size() && each->owner; ++steps) {
            const auto owner = new_objects.find(each->owner);
            if (owner == new_objects.end()) {
                return false;
            }
            each = owner->second;
        }
        return !each->owner && get_column(world::normalize(each->position)) == contents.column;
    };
    std::vector<ObjectId> to_add;
    for (const auto& [id, each] : new_objects) {
        if (belongs_here(each)) {
            to_add.push_back(id);
        }
    }
    Column& loaded = columns_[contents.column];
    if (!contents.values.empty()) {
        loaded.values = std::move(contents.values);
    }
    for (Object& each : contents.objects) {
        const auto found = std::ranges::lower_bound(to_add, each.id);
        if (found != to_add.end() && *found == each.id) {
            to_add.erase(found);
            each.position = !each.owner ? world::normalize(each.position) : world::Position();
            insert(std::move(each));
        }
    }
}

void Objects::send_to_partition(const world::Position& position, std::string name, Values values) {
    column_messages_.push_back({
        .column = get_column(world::normalize(position)),
        .message = {.from = {}, .name = std::move(name), .values = std::move(values)},
    });
}

bool Objects::send_request(ObjectId id, std::string name, Values values) {
    const Object* object = find_character(id);
    const Kind* kind = object != nullptr ? find_kind(*object) : nullptr;
    if (kind == nullptr || !is_valid_request(kind->get_request_types(), name, values)) {
        return false;
    }
    object_messages_.push_back({
        .to = id,
        .message =
            {.from = {}, .name = std::move(name), .values = std::move(values), .is_request = true},
    });
    return true;
}

void Objects::set_object_value(ObjectId id, std::string_view name, Value value) {
    if (Object* found = find_object(id)) {
        sim::set_value(found->values, name, std::move(value));
    }
}

void Objects::find_held_objects(ObjectId holder, std::vector<const Object*>& found) const {
    std::size_t next = found.size();
    while (true) {
        if (const auto held = held_.find(holder); held != held_.end()) {
            for (const Object& each : held->second) {
                found.push_back(&each);
            }
        }
        if (next == found.size()) {
            return;
        }
        holder = found[next]->id;
        next += 1;
    }
}

std::vector<Object> Objects::copy_held_objects(ObjectId holder) const {
    std::vector<const Object*> held;
    find_held_objects(holder, held);
    std::ranges::sort(held, {}, &Object::id);
    return held | std::views::transform([](const Object* each) { return *each; }) |
           std::ranges::to<std::vector>();
}

std::vector<Object> Objects::take_held_objects(ObjectId holder) {
    std::vector<Object> held = copy_held_objects(holder);
    held_.erase(holder);
    for (const Object& each : held) {
        holders_.erase(each.id);
        held_.erase(each.id);
    }
    return held;
}

Object make_character(ObjectId id, const world::Position& position) {
    return {
        .id = id,
        .kind = std::string(kCharacterKind),
        .owner = {},
        .position = world::normalize(position),
        .values = {},
        .velocity = {},
    };
}

void Objects::add_character(CharacterObjects added) {
    Object& character = added.character;
    const ObjectId id = character.id;
    if (!is_character(id) || find_object(id) != nullptr) {
        return;
    }
    character.kind = kCharacterKind;
    character.owner = {};
    character.position = world::normalize(character.position);
    character.velocity = {};
    insert(std::move(character));
    add_held_objects(id, std::move(added.held_objects));
}

CharacterObjects Objects::take_character(ObjectId id) {
    CharacterObjects taken;
    if (find_character(id) != nullptr) {
        taken.held_objects = take_held_objects(id);
        taken.character = take(id);
    }
    return taken;
}

CharacterObjects Objects::copy_character(ObjectId id) const {
    CharacterObjects copied;
    if (const Object* character = find_character(id)) {
        copied.character = *character;
        copied.held_objects = copy_held_objects(id);
    }
    return copied;
}

void Objects::add_held_objects(ObjectId holder, std::vector<Object> objects) {
    // As in load_column, check each object.
    std::map<ObjectId, ObjectId> owners;
    for (const Object& each : objects) {
        if (each.id != holder && find_object(each.id) == nullptr) {
            owners.emplace(each.id, each.owner);
        }
    }
    const auto is_held = [&](ObjectId id) {
        for (std::size_t steps = 0; steps <= owners.size() && id != holder; ++steps) {
            const auto owner = owners.find(id);
            if (owner == owners.end()) {
                return false;
            }
            id = owner->second;
        }
        return id == holder;
    };
    std::set<ObjectId> added;
    for (Object& each : objects) {
        if (owners.contains(each.id) && is_held(each.id) && added.insert(each.id).second) {
            each.position = {};
            each.velocity = {};
            insert(std::move(each));
        }
    }
}

const Object* Objects::find_object(ObjectId id) const {
    const std::vector<Object>* objects = nullptr;
    if (const auto column = column_of_object_.find(id); column != column_of_object_.end()) {
        objects = &columns_.at(column->second).objects;
    } else if (const auto holder = holders_.find(id); holder != holders_.end()) {
        objects = &held_.at(holder->second);
    } else {
        return nullptr;
    }
    const auto found = std::ranges::lower_bound(*objects, id, {}, &Object::id);
    return found != objects->end() && found->id == id ? &*found : nullptr;
}

Object* Objects::find_object(ObjectId id) {
    return const_cast<Object*>(std::as_const(*this).find_object(id)); // NOLINT
}

const Kind* Objects::find_kind(const Object& object) const {
    const auto found = kinds_->by_name.find(object.kind);
    return found != kinds_->by_name.end() ? found->second.get() : nullptr;
}

const Object* Objects::find_character(ObjectId id) const {
    return is_character(id) && column_of_object_.contains(id) ? find_object(id) : nullptr;
}

const world::Position* Objects::find_position(const Object& object) const {
    const Object* current = &object;
    while (current->owner) {
        current = this->find_object(current->owner);
        if (current == nullptr) {
            return nullptr;
        }
    }
    return &current->position;
}

bool Objects::is_present(ObjectId id) const {
    const Object* found = find_object(id);
    return found != nullptr && find_position(*found) != nullptr;
}

bool Objects::has_inside(ObjectId holder, ObjectId id) const {
    for (const Object* current = find_object(id); current != nullptr && current->owner;
         current = find_object(current->owner)) {
        if (current->owner == holder) {
            return true;
        }
    }
    return false;
}

bool Objects::is_awake_beside(world::Sector column, world::Sector other) const {
    return std::abs(column.x - other.x) <= 1 && std::abs(column.z - other.z) <= 1 &&
           awake_.contains(other);
}

void Objects::insert(Object object) {
    std::vector<Object>* objects = nullptr;
    if (object.owner) {
        holders_[object.id] = object.owner;
        objects = &held_[object.owner];
    } else {
        const world::Sector column = get_column(object.position);
        column_of_object_[object.id] = column;
        objects = &columns_[column].objects;
    }
    objects->insert(std::ranges::lower_bound(*objects, object.id, {}, &Object::id),
                    std::move(object));
}

Object Objects::take(ObjectId id) {
    std::vector<Object>* objects = nullptr;
    if (const auto column = column_of_object_.find(id); column != column_of_object_.end()) {
        objects = &columns_.at(column->second).objects;
        column_of_object_.erase(column);
    } else {
        const auto holder = holders_.find(id);
        objects = &held_.at(holder->second);
        holders_.erase(holder);
    }
    const auto found = std::ranges::lower_bound(*objects, id, {}, &Object::id);
    Object object = std::move(*found);
    objects->erase(found);
    if (object.owner && objects->empty()) {
        held_.erase(object.owner);
    }
    return object;
}

void Objects::destroy(ObjectId id) {
    if (find_object(id) == nullptr) {
        return;
    }
    static_cast<void>(take(id));
    static_cast<void>(take_held_objects(id));
}

void Objects::remove_cycles() {
    std::vector<ObjectId> in_cycle;
    for (const auto& [id, first] : holders_) {
        ObjectId owner = first;
        for (std::size_t steps = 0; steps < holders_.size() && holders_.contains(owner); ++steps) {
            owner = holders_.at(owner);
        }
        if (holders_.contains(owner)) {
            in_cycle.push_back(id);
        }
    }
    for (const ObjectId id : in_cycle) {
        if (find_object(id) != nullptr) {
            static_cast<void>(take(id));
        }
    }
}

// A turn may only change objects near it that no earlier turn has changed.
struct Objects::RequestChecker {
    const Objects& objects;
    world::Sector column;
    // Objects that the turn makes can hold ones that it makes later.
    std::vector<ObjectId> created;

    bool operator()(const SetValue& set) const {
        return !set.id || can_change(set.id);
    }
    bool operator()(const Give& give) const {
        if (!can_move(give.id)) {
            return false;
        }
        if (const ObjectId* to = std::get_if<ObjectId>(&give.destination)) {
            return *to != give.id && can_hold(*to) && !objects.has_inside(give.id, *to);
        }
        return is_near(std::get<world::Position>(give.destination));
    }
    bool operator()(const Destroy& destroyed) const {
        return can_move(destroyed.id);
    }
    bool operator()(const Object& object) {
        const bool allowed = object.owner ? can_hold(object.owner) : is_near(object.position);
        created.push_back(object.id);
        return allowed;
    }
    // Messages are always allowed.
    bool operator()(const ObjectMessage& /*message*/) const {
        return true;
    }
    bool operator()(const WorldMessage& /*message*/) const {
        return true;
    }

    [[nodiscard]] bool can_change(ObjectId id) const {
        return objects.find_object(id) != nullptr && objects.is_present(id) &&
               !objects.changed_.contains(id) && objects.is_within_reach(column, id);
    }
    // Only the host takes a player's character out of the world.
    [[nodiscard]] bool can_move(ObjectId id) const {
        return can_change(id) && !is_character(id);
    }
    [[nodiscard]] bool can_hold(ObjectId id) const {
        return (objects.is_present(id) && objects.is_within_reach(column, id)) ||
               std::ranges::contains(created, id);
    }
    [[nodiscard]] bool is_near(const world::Position& position) const {
        return is_same_or_beside(column, get_column(world::normalize(position)));
    }
};

bool Objects::can_apply(const TurnRequests& turn) const {
    RequestChecker checker{.objects = *this, .column = turn.column, .created = {}};
    return std::ranges::all_of(turn.requests,
                               [&](const auto& step) { return std::visit(checker, step); });
}

void Objects::give(const Give& given) {
    // The same turn may have destroyed it already.
    if (find_object(given.id) == nullptr) {
        return;
    }
    Object object = take(given.id);
    if (const world::Position* position = std::get_if<world::Position>(&given.destination)) {
        object.owner = {};
        object.position = world::normalize(*position);
        const Kind* kind = find_kind(object);
        const double stays = kind != nullptr ? kind->get_decay_time(object.values) : kDecayTime;
        set_value(object.values, kDecaysAt, clock_.get_time(tick_) + stays);
    } else {
        object.owner = std::get<ObjectId>(given.destination);
        object.position = {};
        object.velocity = {};
        set_value(object.values, kDecaysAt, {});
    }
    insert(std::move(object));
    changed_.insert(given.id);
}

struct Objects::RequestApplier {
    Objects& objects;
    world::Sector column;

    void operator()(SetValue& set) const {
        if (!set.id) {
            set_value(objects.columns_[column].values, set.name, std::move(set.value));
        } else if (Object* found = objects.find_object(set.id)) {
            set_value(found->values, set.name, std::move(set.value));
            objects.changed_.insert(set.id);
        }
    }
    void operator()(const Give& given) const {
        objects.give(given);
    }
    void operator()(const Destroy& destroyed) const {
        objects.destroy(destroyed.id);
        objects.changed_.insert(destroyed.id);
    }
    void operator()(Object& created) const {
        objects.insert(std::move(created));
    }
    void operator()(ObjectMessage& message) const {
        if (const std::optional<world::Sector> to = objects.find_column(message.to);
            to && *to != column) {
            objects.crossings_.emplace_back(column, *to);
        }
        objects.sent_messages_.push_back(std::move(message));
    }
    void operator()(WorldMessage& sent) const {
        objects.world_messages_.push_back(std::move(sent.message));
    }
};

void Objects::apply(TurnRequests turn) {
    const RequestApplier applier{.objects = *this, .column = turn.column};
    for (auto& step : turn.requests) {
        std::visit(applier, step);
    }
}

void Objects::begin_tick() {
    crossings_.clear();
    world_messages_.clear();
    std::set<world::Sector> awake = find_waking_columns();
    partition_inboxes_.clear();
    for (ColumnMessage& message : std::exchange(column_messages_, {})) {
        partition_inboxes_[message.column].push_back(std::move(message.message));
    }
    // Unload before loading, lowest column first, so that every machine hands
    // out the same ids.
    std::vector<world::Sector> to_unload;
    for (const auto& [column, each] : columns_) {
        if (!awake.contains(column)) {
            to_unload.push_back(column);
        }
    }
    for (const world::Sector column : to_unload) {
        unload_column(column);
    }
    for (const world::Sector column : awake) {
        if (!awake_.contains(column)) {
            ColumnContents contents = storage_->load(column);
            if (!contents.values.empty() || !contents.objects.empty()) {
                contents.column = column;
                load_column(std::move(contents));
            }
        }
    }
    awake_ = std::move(awake);
    for (const world::Sector column : awake_) {
        if (uses_granted_ids_) {
            continue;
        }
        if (const std::optional<IdRange> range = allocator_.refill(columns_[column].ids);
            range && on_grant_) {
            on_grant_(column, *range);
        }
    }
    object_inboxes_.clear();
    request_inboxes_.clear();
    for (ObjectMessage& message : std::exchange(object_messages_, {})) {
        if (column_of_object_.contains(message.to)) {
            auto& inboxes = message.message.is_request ? request_inboxes_ : object_inboxes_;
            inboxes[message.to].push_back(std::move(message.message));
        }
    }
}

void Objects::take_turns(timing::Tick tick, std::map<ObjectId, Controls> controls) {
    tick_ = tick;
    controls_ = std::move(controls);
    const auto partition_kind = kinds_->by_name.find(kPartitionKind);
    // Every awake column has its entry before the turns, so that none is added
    // during them.
    std::vector<std::pair<world::Sector, const Column*>> columns;
    columns.reserve(awake_.size());
    std::size_t objects = 0;
    std::size_t most = 0;
    for (const world::Sector column : awake_) {
        const Column& contents = columns_[column];
        columns.emplace_back(column, &contents);
        objects += contents.objects.size();
        most = std::max(most, contents.objects.size());
    }
    // A column's turns write only to its own list, ids and bodies, so columns take
    // their turns at the same time. The lists in order are what one thread would make.
    std::vector<std::vector<TurnRequests>> taken(columns.size());
    const auto take_column_turns = [&](std::size_t index) {
        const auto& [column, contents] = columns[index];
        std::vector<TurnRequests>& turns = taken[index];
        if (partition_kind != kinds_->by_name.end()) {
            ObjectTurn turn(*this, turns, column, nullptr, nullptr);
            partition_kind->second->step(turn);
        }
        for (const Object& object : contents->objects) {
            if (const Kind* kind = find_kind(object)) {
                ObjectTurn turn(*this, turns, column, &object, &object.position);
                kind->step(turn);
            }
        }
    };
    // Threads do not help while nearly everything is in one column.
    if (objects - most >= kThreadedObjects) {
        work::run_for_each(columns.size(), take_column_turns);
    } else {
        for (std::size_t index = 0; index < columns.size(); ++index) {
            take_column_turns(index);
        }
    }
    for (std::vector<TurnRequests>& turns : taken) {
        turns_.append_range(std::views::as_rvalue(turns));
    }
}

void Objects::remove_decayed() {
    const double now = clock_.get_time(tick_);
    std::vector<ObjectId> decayed;
    for (const world::Sector column : awake_) {
        for (const Object& object : columns_[column].objects) {
            const Value* value = find_value(object.values, kDecaysAt);
            const double* at = value != nullptr ? std::get_if<double>(value) : nullptr;
            if (at != nullptr && *at <= now && !is_character(object.id)) {
                decayed.push_back(object.id);
            }
        }
    }
    for (const ObjectId id : decayed) {
        destroy(id);
    }
}

void Objects::end_tick() {
    changed_.clear();
    for (TurnRequests& turn : std::exchange(turns_, {})) {
        if (can_apply(turn)) {
            apply(std::move(turn));
        }
    }
    changed_.clear();
    remove_decayed();
    // Ordered by sender, so that every machine delivers them the same way.
    std::ranges::stable_sort(sent_messages_, {},
                             [](const ObjectMessage& each) { return each.message.from; });
    for (ObjectMessage& message : std::exchange(sent_messages_, {})) {
        if (find_object(message.to) != nullptr) {
            object_messages_.push_back(std::move(message));
        }
    }
    object_inboxes_.clear();
    request_inboxes_.clear();
    partition_inboxes_.clear();
    controls_.clear();
    kinds_->use_reaches.forget_unasked();
}

std::vector<std::pair<ObjectId, world::Position>>
Objects::find_marked(std::string_view name) const {
    std::vector<std::pair<ObjectId, world::Position>> marked;
    for (const world::Sector column : awake_) {
        const auto found = columns_.find(column);
        if (found == columns_.end()) {
            continue;
        }
        for (const Object& object : found->second.objects) {
            if (const Value* value = find_value(object.values, name);
                value != nullptr && *value == Value(true)) {
                marked.emplace_back(object.id, object.position);
            }
        }
    }
    std::ranges::sort(marked, {}, [](const auto& each) { return each.first; });
    return marked;
}

void Objects::apply_travel(ObjectId id, float turn) {
    Object* found = find_object(id);
    if (found == nullptr) {
        return;
    }
    for (const std::string_view name : {kFacing, kBodyFrom, kBodyTo}) {
        const Value* value = find_value(found->values, name);
        if (const auto* way = value != nullptr ? std::get_if<world::Vec3>(value) : nullptr) {
            sim::set_value(found->values, name, world::rotate_around_up(*way, turn));
        }
    }
    const Value* before = find_value(found->values, kTravels);
    const double* count = before != nullptr ? std::get_if<double>(before) : nullptr;
    sim::set_value(found->values, kTravels, (count != nullptr ? *count : 0.0) + 1.0);
}

void Objects::update_motion(ObjectId id, const world::Position& position, world::Vec3 velocity) {
    Object* found = column_of_object_.contains(id) ? find_object(id) : nullptr;
    if (found == nullptr) {
        return;
    }
    found->velocity = velocity;
    const world::Position normalized = world::normalize(position);
    const world::Sector old_column = get_column(found->position);
    if (get_column(normalized) == old_column) {
        found->position = normalized;
        return;
    }
    Object object = take(id);
    object.position = normalized;
    insert(std::move(object));
}

Surroundings Objects::find_surroundings(world::Sector column) const {
    std::vector<const Object*> nearby;
    for (std::int32_t south = -1; south <= 1; ++south) {
        for (std::int32_t east = -1; east <= 1; ++east) {
            const auto found = columns_.find({column.x + east, 0, column.z + south});
            if (found == columns_.end()) {
                continue;
            }
            for (const Object& object : found->second.objects) {
                nearby.push_back(&object);
            }
        }
    }
    return find_surroundings_among(std::move(nearby));
}

std::vector<world::Portal> Objects::get_portals() const {
    std::vector<std::pair<ObjectId, world::Portal>> found;
    for (const auto& [column, contents] : columns_) {
        for (const Object& object : contents.objects) {
            if (const std::optional<world::Portal> portal = make_portal(object)) {
                found.emplace_back(object.id, *portal);
            }
        }
    }
    std::ranges::sort(found, {}, &std::pair<ObjectId, world::Portal>::first);
    return found | std::views::values | std::ranges::to<std::vector>();
}

namespace {

ObjectInfo make_info(const Object& object) {
    return {
        .id = object.id,
        .kind = object.kind,
        .owner = object.owner,
        .position = object.position,
        .velocity = object.velocity,
    };
}

} // namespace

std::vector<ObjectInfo> Objects::get_objects() const {
    std::vector<ObjectInfo> infos;
    for (const auto& [column, contents] : columns_) {
        infos.append_range(contents.objects | std::views::transform(make_info));
    }
    for (const auto& [holder, objects] : held_) {
        infos.append_range(objects | std::views::transform(make_info));
    }
    std::ranges::sort(infos, {}, &ObjectInfo::id);
    return infos;
}

std::vector<ObjectInfo> Objects::get_held_objects(ObjectId holder) const {
    const auto found = held_.find(holder);
    if (found == held_.end()) {
        return {};
    }
    return found->second | std::views::transform(make_info) | std::ranges::to<std::vector>();
}

const Value* Objects::get_value(ObjectId id, std::string_view name) const {
    const Object* found = find_object(id);
    return found != nullptr ? find_value(found->values, name) : nullptr;
}

const Values* Objects::get_values(ObjectId id) const {
    const Object* found = find_object(id);
    return found != nullptr ? &found->values : nullptr;
}

ObjectsState Objects::save() const {
    ObjectsState state;
    for (const auto& [column, each] : columns_) {
        state.objects.insert(state.objects.end(), each.objects.begin(), each.objects.end());
        if (!each.values.empty() || !each.ids.get_ranges().empty()) {
            state.columns.push_back(
                {.column = column, .values = each.values, .ids = each.ids.get_ranges()});
        }
    }
    for (const auto& [holder, objects] : held_) {
        state.objects.insert(state.objects.end(), objects.begin(), objects.end());
    }
    std::ranges::sort(state.objects, {}, &Object::id);
    state.object_messages = object_messages_;
    state.column_messages = column_messages_;
    state.next_id = allocator_.get_next();
    state.free_ids = allocator_.get_free();
    return state;
}

void Objects::restore(const ObjectsState& state) {
    columns_.clear();
    column_of_object_.clear();
    held_.clear();
    holders_.clear();
    awake_.clear();
    for (const Object& object : state.objects) {
        insert(object);
    }
    for (const ColumnState& column : state.columns) {
        Column& restored = columns_[column.column];
        restored.values = column.values;
        restored.ids.restore(column.ids);
        if (!column.ids.empty()) {
            awake_.insert(column.column);
        }
    }
    remove_cycles();
    object_messages_ = state.object_messages;
    column_messages_ = state.column_messages;
    allocator_.restore(state.next_id, state.free_ids);
    object_inboxes_.clear();
    request_inboxes_.clear();
    partition_inboxes_.clear();
    turns_.clear();
    sent_messages_.clear();
    controls_.clear();
}

} // namespace sim
