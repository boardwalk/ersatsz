#include "sim/objects.h"

#include "sim/hash.h"
#include "world/level.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <optional>
#include <ranges>
#include <utility>

namespace sim {

namespace {

std::uint64_t hash_text(std::uint64_t hash, std::string_view text) {
    hash = hash_bytes(hash, text.size(), 4);
    for (const char c : text) {
        hash = hash_bytes(hash, static_cast<unsigned char>(c), 1);
    }
    return hash;
}

// Relative to a sector, so that the hash does not depend on where in the world
// it is.
std::uint64_t hash_sector(std::uint64_t hash, world::Sector sector, world::Sector from) {
    hash = hash_bytes(hash, static_cast<std::uint32_t>(sector.x - from.x), 4);
    hash = hash_bytes(hash, static_cast<std::uint32_t>(sector.y - from.y), 4);
    return hash_bytes(hash, static_cast<std::uint32_t>(sector.z - from.z), 4);
}

std::uint64_t hash_position(std::uint64_t hash, const world::Position& place, world::Sector from) {
    return hash_metres(hash_sector(hash, place.sector, from), place.offset);
}

std::uint64_t hash_values(std::uint64_t hash, const Values& values, world::Sector from) {
    hash = hash_bytes(hash, values.size(), 4);
    for (const auto& [name, value] : values) {
        hash = hash_text(hash, name);
        hash = hash_bytes(hash, value.index(), 1);
        if (const bool* boolean = std::get_if<bool>(&value)) {
            hash = hash_bytes(hash, *boolean ? 1 : 0, 1);
        } else if (const double* number = std::get_if<double>(&value)) {
            hash = hash_bytes(hash, std::bit_cast<std::uint64_t>(*number), 8);
        } else if (const auto* text = std::get_if<std::string>(&value)) {
            hash = hash_text(hash, *text);
        } else if (const auto* metres = std::get_if<world::Vec3>(&value)) {
            hash = hash_metres(hash, *metres);
        } else if (const ObjectRef* ref = std::get_if<ObjectRef>(&value)) {
            hash = hash_bytes(hash, ref->id, 8);
        } else if (const auto* place = std::get_if<world::Position>(&value)) {
            hash = hash_position(hash, *place, from);
        }
    }
    return hash;
}

std::uint64_t hash_message(std::uint64_t hash, const Message& message, world::Sector from) {
    hash = hash_bytes(hash, message.from, 8);
    hash = hash_text(hash, message.name);
    hash = hash_bytes(hash, message.is_request ? 1 : 0, 1);
    return hash_values(hash, message.values, from);
}

std::uint64_t hash_object(std::uint64_t hash, const Object& object, world::Sector from) {
    hash = hash_bytes(hash, object.id, 8);
    hash = hash_text(hash, object.kind);
    hash = hash_bytes(hash, object.owner, 8);
    if (object.owner == 0) {
        hash = hash_position(hash, object.position, from);
    }
    hash = hash_metres(hash, object.velocity);
    return hash_values(hash, object.values, from);
}

world::Sector get_column(const world::Position& place) {
    return {place.sector.x, 0, place.sector.z};
}

float get_length(world::Vec3 metres) {
    return std::sqrt((metres.x * metres.x) + (metres.y * metres.y) + (metres.z * metres.z));
}

} // namespace

// `self` is null in a partition's turn. Objects do not move in memory until
// the turns are over, so it can be kept.
class Objects::ObjectTurn final : public Turn {
public:
    ObjectTurn(Objects& objects, world::Sector column, const Object* self,
               const world::Position* place)
        : objects_(objects), column_(column), self_object_(self),
          self_(self != nullptr ? self->id : 0), place_(place), asked_(objects.turns_.size()) {
        objects_.turns_.push_back({.column = column, .requests = {}});
    }

    [[nodiscard]] ObjectId get_self() const override {
        return self_;
    }

    [[nodiscard]] std::optional<ObjectInfo> find_object(ObjectId id) const override {
        const Object* object = find_visible(id);
        if (object == nullptr) {
            return std::nullopt;
        }
        const Body* body = id == self_ ? find_body() : nullptr;
        return ObjectInfo{
            .id = object->id,
            .kind = object->kind,
            .owner = object->owner,
            .position = body != nullptr ? world::normalize(body->get_position())
                                        : *objects_.find_position(*object),
            .velocity = body != nullptr ? body->get_velocity() : object->velocity,
        };
    }

    [[nodiscard]] const Value* get_value(ObjectId id, std::string_view name) const override {
        // Values that this turn has set come first.
        if (id == self_) {
            for (const auto& step : get_changes() | std::views::reverse) {
                const SetValue* set = std::get_if<SetValue>(&step);
                if (set != nullptr && set->name == name) {
                    return std::holds_alternative<std::monostate>(set->value) ? nullptr
                                                                              : &set->value;
                }
            }
        }
        if (id == 0) {
            const auto column = objects_.columns_.find(column_);
            return self_ == 0 && column != objects_.columns_.end()
                       ? find_value(column->second.values, name)
                       : nullptr;
        }
        const Object* object = find_visible(id);
        return object != nullptr ? find_value(object->values, name) : nullptr;
    }

    [[nodiscard]] std::vector<ObjectId> find_near(float reach) const override {
        std::vector<ObjectId> ids;
        const std::optional<world::Position> here = find_place();
        const auto add_if_near = [&](ObjectId id, const world::Position& position) {
            if (id == self_) {
                return;
            }
            if (!here ? get_column(position) == column_
                      : get_length(world::get_offset(*here, position)) <= reach) {
                ids.push_back(id);
            }
        };
        for (const world::Sector column : objects_.awake_) {
            const auto found = objects_.columns_.find(column);
            if (found == objects_.columns_.end() || !objects_.is_awake_beside(column_, column)) {
                continue;
            }
            for (const Object& object : found->second.objects) {
                add_if_near(object.id, object.position);
            }
        }
        std::ranges::sort(ids);
        return ids;
    }

    [[nodiscard]] world::Vec3 get_offset_to(ObjectId other) const override {
        const std::optional<ObjectInfo> info = find_object(other);
        const std::optional<world::Position> here = find_place();
        return here && info ? world::get_offset(*here, info->position) : world::Vec3();
    }

    [[nodiscard]] std::vector<ObjectId> get_held_objects(ObjectId holder) const override {
        std::vector<ObjectId> ids;
        const auto found = objects_.held_.find(holder);
        if (found != objects_.held_.end() && find_object(holder)) {
            for (const Object& object : found->second) {
                ids.push_back(object.id);
            }
        }
        return ids;
    }

    [[nodiscard]] const std::vector<Message>& get_messages() const override {
        static const std::vector<Message> none;
        if (self_ == 0) {
            const auto inbox = objects_.partition_inboxes_.find(column_);
            return inbox == objects_.partition_inboxes_.end() ? none : inbox->second;
        }
        const auto inbox = objects_.object_inboxes_.find(self_);
        return inbox == objects_.object_inboxes_.end() ? none : inbox->second;
    }

    [[nodiscard]] const std::vector<Message>& get_requests() const override {
        static const std::vector<Message> none;
        const auto inbox = objects_.request_inboxes_.find(self_);
        return inbox == objects_.request_inboxes_.end() ? none : inbox->second;
    }

    [[nodiscard]] const Controls* get_controls() const override {
        const auto found = objects_.controls_.find(self_);
        return found == objects_.controls_.end() ? nullptr : &found->second;
    }

    [[nodiscard]] Body* get_body() override {
        return find_body();
    }

    [[nodiscard]] bool is_usable(ObjectId id) const override {
        const Object* object = find_visible(id);
        const auto kind =
            object != nullptr ? objects_.kinds_.find(object->kind) : objects_.kinds_.end();
        return kind != objects_.kinds_.end() && kind->second->is_usable();
    }

    void use(ObjectId id, ObjectId with) override {
        if (!is_usable(id)) {
            return;
        }
        const Object* used = objects_.find_object(id);
        const world::Position* place = objects_.find_position(*used);
        ObjectTurn turn(objects_, get_column(*place), used, place);
        objects_.kinds_.find(used->kind)->second->use(turn, self_, with);
    }

    void set_value(std::string_view name, Value value) override {
        get_changes().emplace_back(
            SetValue{.id = self_, .name = std::string(name), .value = std::move(value)});
    }

    void give(ObjectId id, const Destination& destination) override {
        get_changes().emplace_back(Give{.id = id, .destination = destination});
    }

    ObjectId make(std::string_view kind, const Destination& destination, Values values) override {
        if (!objects_.kinds_.contains(kind)) {
            return 0;
        }
        const ObjectId id = objects_.columns_[column_].ids.take();
        if (id != 0) {
            const world::Position* place = std::get_if<world::Position>(&destination);
            get_changes().emplace_back(Object{
                .id = id,
                .kind = std::string(kind),
                .owner = place != nullptr ? 0 : std::get<ObjectId>(destination),
                .position = place != nullptr ? world::normalize(*place) : world::Position(),
                .values = std::move(values),
                .velocity = {},
            });
        }
        return id;
    }

    void destroy(ObjectId id) override {
        get_changes().emplace_back(Destroy{.id = id});
    }

    void send_message(ObjectId to, std::string name, Values values) override {
        get_changes().emplace_back(ObjectMessage{
            .to = to,
            .message = {.from = self_, .name = std::move(name), .values = std::move(values)},
        });
    }

    void send_to_world(std::string name, Values values) override {
        get_changes().emplace_back(WorldMessage{
            .message = {.from = self_, .name = std::move(name), .values = std::move(values)},
        });
    }

private:
    // The turn's own body, or null if it has none.
    [[nodiscard]] Body* find_body() const {
        return objects_.bodies_ != nullptr && self_ != 0 ? objects_.bodies_->find_body(self_)
                                                         : nullptr;
    }

    // Returns nothing in a partition's turn.
    [[nodiscard]] std::optional<world::Position> find_place() const {
        if (place_ == nullptr) {
            return std::nullopt;
        }
        const Body* body = find_body();
        return body != nullptr ? world::normalize(body->get_position()) : *place_;
    }

    [[nodiscard]] bool is_awake_beside(const world::Position& place) const {
        return objects_.is_awake_beside(column_, get_column(place));
    }

    [[nodiscard]] const Object* find_visible(ObjectId id) const {
        // Scripts mostly ask about their own object.
        if (id == self_) {
            return self_object_;
        }
        const Object* object = objects_.find_object(id);
        const world::Position* place =
            object != nullptr ? objects_.find_position(*object) : nullptr;
        return place != nullptr && is_awake_beside(*place) ? object : nullptr;
    }

    [[nodiscard]] Requests& get_changes() {
        return objects_.turns_[asked_].requests;
    }
    [[nodiscard]] const Requests& get_changes() const {
        return objects_.turns_[asked_].requests;
    }

    Objects& objects_;
    world::Sector column_;
    const Object* self_object_;
    ObjectId self_;
    const world::Position* place_;
    std::size_t asked_;
};

namespace {

// Contents stay stored after a column wakes, so that a simulation restored to
// an earlier tick loads the same ones.
class MemoryStorage final : public ColumnStorage {
public:
    [[nodiscard]] ColumnContents load(world::Sector column) override {
        const auto found = columns_.find(column);
        return found == columns_.end()
                   ? ColumnContents{.column = column, .values = {}, .objects = {}}
                   : found->second;
    }

    void save(ColumnContents contents, bool replace) override {
        ColumnContents& existing = columns_[contents.column];
        if (replace) {
            existing = std::move(contents);
            return;
        }
        existing.column = contents.column;
        existing.objects.append_range(std::views::as_rvalue(contents.objects));
        std::ranges::sort(existing.objects, {}, &Object::id);
    }

private:
    std::map<world::Sector, ColumnContents> columns_;
};

class EmptyStorage final : public ColumnStorage {
public:
    [[nodiscard]] ColumnContents load(world::Sector column) override {
        return {.column = column, .values = {}, .objects = {}};
    }
    void save(ColumnContents /*contents*/, bool /*replace*/) override {}
};

} // namespace

ColumnStorage& get_empty_storage() {
    static EmptyStorage nobody;
    return nobody;
}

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
    : kinds_(std::move(kinds)), own_storage_(std::make_unique<MemoryStorage>()),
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
    return 0;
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

ColumnObjects Objects::save_column(world::Sector column) const {
    ColumnObjects saved{
        .column = column,
        .values = {},
        .ids = {},
        .objects = {},
        .object_messages = {},
        .column_messages = {},
    };
    if (const auto found = columns_.find(column); found != columns_.end()) {
        saved.values = found->second.values;
        saved.ids = found->second.ids.get_ranges();
        for (const Object& object : found->second.objects) {
            saved.objects.push_back(object);
            saved.objects.append_range(std::views::as_rvalue(copy_held_objects(object.id)));
        }
    }
    std::ranges::sort(saved.objects, {}, &Object::id);
    for (const ObjectMessage& message : object_messages_) {
        if (is_over(message.to, column)) {
            saved.object_messages.push_back(message);
        }
    }
    for (const ColumnMessage& message : column_messages_) {
        if (message.column == column) {
            saved.column_messages.push_back(message.message);
        }
    }
    return saved;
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
        if (each.owner == 0) {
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

std::uint64_t Objects::hash_column(std::uint64_t hash, world::Sector column) const {
    const ColumnObjects saved = save_column(column);
    hash = hash_bytes(hash, saved.objects.size(), 4);
    for (const Object& object : saved.objects) {
        hash = hash_object(hash, object, column);
    }
    hash = hash_values(hash, saved.values, column);
    for (const IdRange& range : saved.ids) {
        hash = hash_bytes(hash, range.first, 8);
        hash = hash_bytes(hash, range.end, 8);
    }
    hash = hash_bytes(hash, saved.object_messages.size(), 4);
    for (const ObjectMessage& message : saved.object_messages) {
        hash = hash_bytes(hash, message.to, 8);
        hash = hash_message(hash, message.message, column);
    }
    hash = hash_bytes(hash, saved.column_messages.size(), 4);
    for (const Message& message : saved.column_messages) {
        hash = hash_message(hash, message, column);
    }
    return hash;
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
        for (std::size_t steps = 0; steps <= new_objects.size() && each->owner != 0; ++steps) {
            const auto owner = new_objects.find(each->owner);
            if (owner == new_objects.end()) {
                return false;
            }
            each = owner->second;
        }
        return each->owner == 0 && get_column(world::normalize(each->position)) == contents.column;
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
            each.position = each.owner == 0 ? world::normalize(each.position) : world::Position();
            insert(std::move(each));
        }
    }
}

void Objects::send_to_partition(const world::Position& position, std::string name, Values values) {
    column_messages_.push_back({
        .column = get_column(world::normalize(position)),
        .message = {.from = 0, .name = std::move(name), .values = std::move(values)},
    });
}

bool Objects::send_request(ObjectId id, std::string name, Values values) {
    const Object* object = find_character(id);
    const auto kind = object != nullptr ? kinds_.find(object->kind) : kinds_.end();
    if (kind == kinds_.end() ||
        !is_valid_request(kind->second->get_request_types(), name, values)) {
        return false;
    }
    object_messages_.push_back({
        .to = id,
        .message =
            {.from = 0, .name = std::move(name), .values = std::move(values), .is_request = true},
    });
    return true;
}

void Objects::set_object_value(ObjectId id, std::string_view name, Value value) {
    if (Object* found = find_object(id)) {
        sim::set_value(found->values, name, std::move(value));
    }
}

void Objects::put_object(ObjectId id, const world::Position& position) {
    if (find_object(id) != nullptr && !is_character(id)) {
        Object object = take(id);
        object.owner = 0;
        object.position = world::normalize(position);
        insert(std::move(object));
    }
}

std::vector<Object> Objects::copy_held_objects(ObjectId holder) const {
    std::vector<Object> held;
    std::vector<ObjectId> holders = {holder};
    for (std::size_t next = 0; next < holders.size(); ++next) {
        const auto found = held_.find(holders[next]);
        if (found == held_.end()) {
            continue;
        }
        for (const Object& each : found->second) {
            holders.push_back(each.id);
            held.push_back(each);
        }
    }
    std::ranges::sort(held, {}, &Object::id);
    return held;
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
        .owner = 0,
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
    character.owner = 0;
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

const Object* Objects::find_character(ObjectId id) const {
    return is_character(id) && column_of_object_.contains(id) ? find_object(id) : nullptr;
}

const world::Position* Objects::find_position(const Object& object) const {
    const Object* current = &object;
    while (current->owner != 0) {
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
    for (const Object* current = find_object(id); current != nullptr && current->owner != 0;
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
    if (object.owner != 0) {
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
    if (object.owner != 0 && objects->empty()) {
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
bool Objects::can_apply(const TurnRequests& turn) const {
    // Objects that the turn makes can hold ones that it makes later.
    std::vector<ObjectId> created;
    const auto can_change = [&](ObjectId id) {
        return find_object(id) != nullptr && is_present(id) && !changed_.contains(id) &&
               is_within_reach(turn.column, id);
    };
    // Only the host takes a player's character out of the world.
    const auto can_move = [&](ObjectId id) { return can_change(id) && !is_character(id); };
    const auto can_hold = [&](ObjectId id) {
        return (is_present(id) && is_within_reach(turn.column, id)) ||
               std::ranges::find(created, id) != created.end();
    };
    const auto is_near = [&](const world::Position& position) {
        return is_same_or_beside(turn.column, get_column(world::normalize(position)));
    };
    const auto can_give = [&](const Give& give) {
        if (const ObjectId* to = std::get_if<ObjectId>(&give.destination)) {
            return *to != give.id && can_hold(*to) && !has_inside(give.id, *to);
        }
        return is_near(std::get<world::Position>(give.destination));
    };
    const auto can_run = [&](const auto& step) {
        if (const SetValue* change = std::get_if<SetValue>(&step)) {
            return change->id == 0 || can_change(change->id);
        }
        if (const Give* give = std::get_if<Give>(&step)) {
            return can_move(give->id) && can_give(*give);
        }
        if (const Destroy* destroyed = std::get_if<Destroy>(&step)) {
            return can_move(destroyed->id);
        }
        if (const Object* object = std::get_if<Object>(&step)) {
            const bool allowed =
                object->owner != 0 ? can_hold(object->owner) : is_near(object->position);
            created.push_back(object->id);
            return allowed;
        }
        return true;
    };
    return std::ranges::all_of(turn.requests, can_run);
}

void Objects::apply(TurnRequests turn) {
    for (auto& step : turn.requests) {
        if (SetValue* change = std::get_if<SetValue>(&step)) {
            if (change->id == 0) {
                set_value(columns_[turn.column].values, change->name, std::move(change->value));
            } else if (Object* found = find_object(change->id)) {
                set_value(found->values, change->name, std::move(change->value));
                changed_.insert(change->id);
            }
        } else if (const Give* give = std::get_if<Give>(&step)) {
            // This turn may have destroyed it already.
            if (find_object(give->id) == nullptr) {
                continue;
            }
            Object object = take(give->id);
            if (const world::Position* position =
                    std::get_if<world::Position>(&give->destination)) {
                object.owner = 0;
                object.position = world::normalize(*position);
            } else {
                object.owner = std::get<ObjectId>(give->destination);
                object.position = {};
                object.velocity = {};
            }
            insert(std::move(object));
            changed_.insert(give->id);
        } else if (const Destroy* destroyed = std::get_if<Destroy>(&step)) {
            destroy(destroyed->id);
            changed_.insert(destroyed->id);
        } else if (Object* created = std::get_if<Object>(&step)) {
            insert(std::move(*created));
        } else if (ObjectMessage* message = std::get_if<ObjectMessage>(&step)) {
            if (const std::optional<world::Sector> column = find_column(message->to);
                column && *column != turn.column) {
                crossings_.emplace_back(turn.column, *column);
            }
            sent_messages_.push_back(std::move(*message));
        } else if (WorldMessage* sent = std::get_if<WorldMessage>(&step)) {
            world_messages_.push_back(std::move(sent->message));
        }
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

void Objects::take_turns(std::map<ObjectId, Controls> controls) {
    controls_ = std::move(controls);
    const auto partition_kind = kinds_.find(kPartitionKind);
    for (const world::Sector column : awake_) {
        if (partition_kind != kinds_.end()) {
            ObjectTurn turn(*this, column, nullptr, nullptr);
            partition_kind->second->step(turn);
        }
        for (const Object& object : columns_[column].objects) {
            const auto kind = kinds_.find(object.kind);
            if (kind != kinds_.end()) {
                ObjectTurn turn(*this, column, &object, &object.position);
                kind->second->step(turn);
            }
        }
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
}

std::vector<std::pair<ObjectId, world::Position>> Objects::find_walkers() const {
    std::vector<std::pair<ObjectId, world::Position>> walkers;
    for (const world::Sector column : awake_) {
        const auto found = columns_.find(column);
        if (found == columns_.end()) {
            continue;
        }
        for (const Object& object : found->second.objects) {
            const Value* value = find_value(object.values, kWalks);
            if (const bool* walks = value != nullptr ? std::get_if<bool>(value) : nullptr;
                walks != nullptr && *walks) {
                walkers.emplace_back(object.id, object.position);
            }
        }
    }
    std::ranges::sort(walkers, {}, [](const auto& each) { return each.first; });
    return walkers;
}

void Objects::apply_travel(ObjectId id, std::uint8_t quarter_turns) {
    Object* found = find_object(id);
    if (found == nullptr) {
        return;
    }
    for (const std::string_view name : {kFacing, kHitFrom, kHitTo}) {
        const Value* value = find_value(found->values, name);
        if (const auto* way = value != nullptr ? std::get_if<world::Vec3>(value) : nullptr) {
            sim::set_value(found->values, name, world::rotate_quarters(*way, quarter_turns));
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

std::vector<SolidBox> Objects::find_solid_boxes(world::Sector column) const {
    std::vector<SolidBox> boxes;
    for (std::int32_t south = -1; south <= 1; ++south) {
        for (std::int32_t east = -1; east <= 1; ++east) {
            const auto found = columns_.find({column.x + east, 0, column.z + south});
            if (found == columns_.end()) {
                continue;
            }
            for (const Object& object : found->second.objects) {
                const Value* box = find_value(object.values, kBox);
                if (const auto* size = box != nullptr ? std::get_if<world::Vec3>(box) : nullptr) {
                    boxes.push_back({.id = object.id, .corner = object.position, .size = *size});
                }
            }
        }
    }
    std::ranges::sort(boxes, {}, &SolidBox::id);
    return boxes;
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

bool is_look_current(const Look& look, const Values& values) {
    return std::ranges::all_of(look.read_values, [&](const auto& read) {
        const Value* now = find_value(values, read.first);
        return now != nullptr ? *now == read.second
                              : std::holds_alternative<std::monostate>(read.second);
    });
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
