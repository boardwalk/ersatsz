#include "sim/objects.h"

#include "sim/hash.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <iterator>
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

// A sector is counted from another, as everything that says where is.
std::uint64_t hash_sector(std::uint64_t hash, world::Sector sector, world::Sector from) {
    hash = hash_bytes(hash, static_cast<std::uint32_t>(sector.x - from.x), 4);
    hash = hash_bytes(hash, static_cast<std::uint32_t>(sector.y - from.y), 4);
    return hash_bytes(hash, static_cast<std::uint32_t>(sector.z - from.z), 4);
}

std::uint64_t hash_place(std::uint64_t hash, const world::Position& place, world::Sector from) {
    return hash_metres(hash_sector(hash, place.sector, from), place.offset);
}

std::uint64_t hash_values(std::uint64_t hash, const Values& values, world::Sector from) {
    hash = hash_bytes(hash, values.size(), 4);
    for (const auto& [name, value] : values) {
        hash = hash_text(hash, name);
        hash = hash_bytes(hash, value.index(), 1);
        if (const bool* truth = std::get_if<bool>(&value)) {
            hash = hash_bytes(hash, *truth ? 1 : 0, 1);
        } else if (const double* number = std::get_if<double>(&value)) {
            hash = hash_bytes(hash, std::bit_cast<std::uint64_t>(*number), 8);
        } else if (const auto* text = std::get_if<std::string>(&value)) {
            hash = hash_text(hash, *text);
        } else if (const auto* metres = std::get_if<world::Vec3>(&value)) {
            hash = hash_metres(hash, *metres);
        } else if (const Ref* ref = std::get_if<Ref>(&value)) {
            hash = hash_bytes(hash, ref->id, 8);
        } else if (const auto* place = std::get_if<world::Position>(&value)) {
            hash = hash_place(hash, *place, from);
        }
    }
    return hash;
}

std::uint64_t hash_message(std::uint64_t hash, const Message& message, world::Sector from) {
    hash = hash_bytes(hash, message.from, 8);
    hash = hash_text(hash, message.what);
    return hash_values(hash, message.with, from);
}

std::uint64_t hash_object(std::uint64_t hash, const Object& object, world::Sector from) {
    hash = hash_bytes(hash, object.id, 8);
    hash = hash_text(hash, object.kind);
    hash = hash_bytes(hash, object.owner, 8);
    // One that is held is nowhere of its own.
    if (object.owner == 0) {
        hash = hash_place(hash, object.place, from);
    }
    hash = hash_metres(hash, object.velocity);
    return hash_values(hash, object.carrying, from);
}

world::Sector column_of(const world::Position& place) {
    return {place.sector.x, 0, place.sector.z};
}

float length(world::Vec3 metres) {
    return std::sqrt((metres.x * metres.x) + (metres.y * metres.y) + (metres.z * metres.z));
}

} // namespace

// A turn: of an object, or of a partition's own rule, which has no object and
// is nought. What it asks for is kept until it is over, and done as the
// tick ends.
class Objects::Taking final : public Turn {
public:
    // One turn is taken at a time: what this one asks for is the last of
    // what has been asked in the tick.
    Taking(Objects& objects, world::Sector column, ObjectId self, const world::Position* place)
        : objects_(objects), column_(column), self_(self), place_(place),
          asked_(objects.asked_.size()) {
        objects_.asked_.push_back({.column = column, .steps = {}});
    }

    [[nodiscard]] ObjectId self() const override {
        return self_;
    }

    [[nodiscard]] std::optional<Seen> seen(ObjectId id) const override {
        if (const Seen* character = objects_.character(id)) {
            return beside(character->place) ? std::optional(*character) : std::nullopt;
        }
        const Object* object = visible(id);
        if (object == nullptr) {
            return std::nullopt;
        }
        return Seen{
            .id = object->id,
            .kind = object->kind,
            .owner = object->owner,
            .place = *objects_.place_of(*object),
            .velocity = object->velocity,
        };
    }

    [[nodiscard]] const Value* carried(ObjectId id, std::string_view name) const override {
        // What this turn has asked to be carried is what it reads.
        for (const auto& step : steps() | std::views::reverse) {
            const Carry* carry = std::get_if<Carry>(&step);
            if (carry != nullptr && carry->id == id && carry->name == name) {
                return std::holds_alternative<std::monostate>(carry->value) ? nullptr
                                                                            : &carry->value;
            }
        }
        if (id == 0) {
            const auto column = objects_.columns_.find(column_);
            return self_ == 0 && column != objects_.columns_.end()
                       ? value_of(column->second.carrying, name)
                       : nullptr;
        }
        const Object* object = visible(id);
        return object != nullptr ? value_of(object->carrying, name) : nullptr;
    }

    [[nodiscard]] std::vector<ObjectId> near(float reach) const override {
        std::vector<ObjectId> near;
        const auto within = [&](ObjectId id, const world::Position& place) {
            if (id == self_) {
                return;
            }
            // A partition's own rule has everything over its column.
            if (place_ == nullptr ? column_of(place) == column_
                                  : length(world::from_to(*place_, place)) <= reach) {
                near.push_back(id);
            }
        };
        for (const world::Sector column : objects_.awake_) {
            const auto found = objects_.columns_.find(column);
            if (found == objects_.columns_.end() || !objects_.beside(column_, column)) {
                continue;
            }
            for (const Object& object : found->second.objects) {
                within(object.id, object.place);
            }
        }
        for (const Seen& character : objects_.characters_) {
            if (beside(character.place)) {
                within(character.id, character.place);
            }
        }
        std::ranges::sort(near);
        return near;
    }

    [[nodiscard]] world::Vec3 toward(ObjectId other) const override {
        const std::optional<Seen> there = seen(other);
        return place_ != nullptr && there ? world::from_to(*place_, there->place) : world::Vec3();
    }

    [[nodiscard]] std::vector<ObjectId> held(ObjectId by) const override {
        std::vector<ObjectId> held;
        const auto found = objects_.held_.find(by);
        if (found != objects_.held_.end() && seen(by)) {
            for (const Object& object : found->second) {
                held.push_back(object.id);
            }
        }
        return held;
    }

    [[nodiscard]] const std::vector<Message>& messages() const override {
        static const std::vector<Message> none;
        if (self_ == 0) {
            const auto heard = objects_.partitions_hearing_.find(column_);
            return heard == objects_.partitions_hearing_.end() ? none : heard->second;
        }
        const auto heard = objects_.hearing_.find(self_);
        return heard == objects_.hearing_.end() ? none : heard->second;
    }

    void carry(ObjectId id, std::string_view name, Value value) override {
        // Nought is the partition, in its own turn, and nothing in another.
        if (id != 0 || self_ == 0) {
            steps().emplace_back(
                Carry{.id = id, .name = std::string(name), .value = std::move(value)});
        }
    }

    void give(ObjectId id, const Where& where) override {
        steps().emplace_back(Give{.id = id, .where = where});
    }

    ObjectId make(std::string_view kind, const Where& where, Values carrying) override {
        if (!objects_.kinds_.contains(kind)) {
            return 0;
        }
        const ObjectId id = objects_.columns_[column_].ids.take();
        if (id != 0) {
            const world::Position* place = std::get_if<world::Position>(&where);
            steps().emplace_back(Object{
                .id = id,
                .kind = std::string(kind),
                .owner = place != nullptr ? 0 : std::get<ObjectId>(where),
                .place = place != nullptr ? world::normalized(*place) : world::Position(),
                .carrying = std::move(carrying),
                .velocity = {},
            });
        }
        return id;
    }

    void destroy(ObjectId id) override {
        steps().emplace_back(Destroy{.id = id});
    }

    void send(ObjectId to, std::string what, Values with) override {
        steps().emplace_back(Due{
            .to = to,
            .message = {.from = self_, .what = std::move(what), .with = std::move(with)},
        });
    }

    void world(std::string what, Values with) override {
        steps().emplace_back(ToWorld{
            .message = {.from = self_, .what = std::move(what), .with = std::move(with)},
        });
    }

    void go(world::Vec3 velocity) override {
        if (self_ != 0 && objects_.object(self_) != nullptr) {
            objects_.going_[self_] = velocity;
        }
    }

private:
    // Whether a place is over a column this turn may see into.
    [[nodiscard]] bool beside(const world::Position& place) const {
        return objects_.beside(column_, column_of(place));
    }

    // An object this turn may see: one that lies over a column it may see
    // into, or is held by what is there.
    [[nodiscard]] const Object* visible(ObjectId id) const {
        const Object* object = objects_.object(id);
        const world::Position* place = object != nullptr ? objects_.place_of(*object) : nullptr;
        return place != nullptr && beside(*place) ? object : nullptr;
    }

    // What this turn has asked for so far.
    [[nodiscard]] Steps& steps() {
        return objects_.asked_[asked_].steps;
    }
    [[nodiscard]] const Steps& steps() const {
        return objects_.asked_[asked_].steps;
    }

    Objects& objects_;
    world::Sector column_;
    ObjectId self_;
    const world::Position* place_;
    std::size_t asked_;
};

namespace {

// Keeps the columns at rest in memory: what a column woke with is still
// kept until the column rests again, so that a simulation put back to
// before it woke is given the same.
class Remembering final : public Keeper {
public:
    [[nodiscard]] Rested wake(world::Sector column) override {
        const auto found = resting_.find(column);
        return found == resting_.end() ? Rested{.column = column, .carrying = {}, .objects = {}}
                                       : found->second;
    }

    void rest(Rested rested, bool whole) override {
        Rested& kept = resting_[rested.column];
        if (whole) {
            kept = std::move(rested);
            return;
        }
        kept.column = rested.column;
        std::ranges::move(rested.objects, std::back_inserter(kept.objects));
        std::ranges::sort(kept.objects, {}, &Object::id);
    }

private:
    std::map<world::Sector, Rested> resting_;
};

class Nobody final : public Keeper {
public:
    [[nodiscard]] Rested wake(world::Sector column) override {
        return {.column = column, .carrying = {}, .objects = {}};
    }
    void rest(Rested /*rested*/, bool /*whole*/) override {}
};

} // namespace

Keeper& nobody() {
    static Nobody nobody;
    return nobody;
}

ObjectsKept at_rest(ObjectsKept kept) {
    IdAllocator allocator;
    allocator.restore(kept.next_id, std::move(kept.free_ids));
    for (const ColumnKept& column : kept.columns) {
        allocator.take_back(column.ids);
    }
    kept.objects.clear();
    kept.columns.clear();
    kept.due.clear();
    kept.next_id = allocator.next();
    kept.free_ids = allocator.free();
    return kept;
}

Objects::Objects(Kinds kinds)
    : kinds_(std::move(kinds)), own_(std::make_unique<Remembering>()), keeper_(own_.get()) {}

Objects::~Objects() = default;

void Objects::kept_by(Keeper& keeper) {
    keeper_ = &keeper;
}

// What is over a column, as it would go to rest: the objects that lie over
// it, and all that each holds.
Rested Objects::rested(world::Sector column) const {
    Rested rested{.column = column, .carrying = {}, .objects = {}};
    const auto found = columns_.find(column);
    if (found == columns_.end()) {
        return rested;
    }
    rested.carrying = found->second.carrying;
    for (const Object& lying : found->second.objects) {
        rested.objects.push_back(lying);
        std::ranges::move(holding(lying.id), std::back_inserter(rested.objects));
    }
    std::ranges::sort(rested.objects, {}, &Object::id);
    return rested;
}

std::vector<Rested> Objects::columns() const {
    std::vector<Rested> all;
    for (const auto& [column, each] : columns_) {
        if (!each.carrying.empty() || !each.objects.empty()) {
            all.push_back(rested(column));
        }
    }
    return all;
}

void Objects::given_ids() {
    given_ids_ = true;
}

void Objects::grant(world::Sector column, IdRange range) {
    columns_[column].ids.add(range);
}

void Objects::granting(std::function<void(world::Sector, IdRange)> granted) {
    granted_ = std::move(granted);
}

std::set<world::Sector> Objects::waking(const std::vector<Seen>& characters) const {
    // Awake: over a column a character is over or beside, or told
    // something.
    std::set<world::Sector> awake;
    for (const Seen& character : characters) {
        const world::Sector over = column_of(character.place);
        for (std::int32_t south = -1; south <= 1; ++south) {
            for (std::int32_t east = -1; east <= 1; ++east) {
                awake.insert({over.x + east, 0, over.z + south});
            }
        }
    }
    for (const Told& told : told_) {
        awake.insert(told.column);
    }
    return awake;
}

std::vector<world::Sector> Objects::occupied() const {
    // What has been said to a column's partition and not heard is over it
    // too.
    std::set<world::Sector> all;
    for (const auto& [column, each] : columns_) {
        all.insert(column);
    }
    for (const Told& told : told_) {
        all.insert(told.column);
    }
    return {all.begin(), all.end()};
}

// What holds an object, all the way up: itself, if nothing holds it; and
// nought of one that is held by itself, by way of others.
ObjectId Objects::top(ObjectId id) const {
    for (std::size_t up = 0; up <= holder_.size(); ++up) {
        const auto holder = holder_.find(id);
        if (holder == holder_.end()) {
            return id;
        }
        id = holder->second;
    }
    return 0;
}

// Whether an object or a character is over a column: it lies over it, or is
// one of the characters over it, or what holds it does or is, all the way
// up.
bool Objects::is_over(ObjectId id, world::Sector column,
                      const std::vector<ObjectId>& characters) const {
    const ObjectId top = this->top(id);
    if (const auto where = where_.find(top); where != where_.end()) {
        return where->second == column;
    }
    return std::ranges::find(characters, top) != characters.end();
}

// The column an object or a character is over, as the tick began, if it is
// anywhere.
std::optional<world::Sector> Objects::home(ObjectId id) const {
    if (const Seen* seen = character(id)) {
        return column_of(seen->place);
    }
    const Object* found = object(id);
    const world::Position* place = found != nullptr ? place_of(*found) : nullptr;
    return place != nullptr ? std::optional(column_of(*place)) : std::nullopt;
}

namespace {

// Whether a column is another or beside it.
bool reaches(world::Sector column, world::Sector other) {
    return std::abs(column.x - other.x) <= 1 && std::abs(column.z - other.z) <= 1;
}

} // namespace

// Whether an object or a character is where a turn taken over a column may
// change it: over that column or one beside it.
bool Objects::within_reach(world::Sector column, ObjectId id) const {
    const std::optional<world::Sector> over = home(id);
    return over && reaches(column, *over);
}

ColumnObjects Objects::over(world::Sector column, const std::vector<ObjectId>& characters) const {
    ColumnObjects all{
        .column = column,
        .carrying = {},
        .ids = {},
        .objects = {},
        .due = {},
        .told = {},
    };
    if (const auto found = columns_.find(column); found != columns_.end()) {
        all.carrying = found->second.carrying;
        all.ids = found->second.ids.ranges();
        for (const Object& lying : found->second.objects) {
            all.objects.push_back(lying);
            std::ranges::move(holding(lying.id), std::back_inserter(all.objects));
        }
    }
    for (const ObjectId character : characters) {
        std::ranges::move(holding(character), std::back_inserter(all.objects));
    }
    std::ranges::sort(all.objects, {}, &Object::id);
    for (const Due& due : due_) {
        if (is_over(due.to, column, characters)) {
            all.due.push_back(due);
        }
    }
    for (const Told& told : told_) {
        if (told.column == column) {
            all.told.push_back(told.message);
        }
    }
    return all;
}

void Objects::drop_over(world::Sector column, const std::vector<ObjectId>& characters) {
    std::erase_if(due_, [&](const Due& due) { return is_over(due.to, column, characters); });
    std::erase_if(told_, [&](const Told& told) { return told.column == column; });
    if (const auto found = columns_.find(column); found != columns_.end()) {
        for (const Object& lying : found->second.objects) {
            static_cast<void>(take_held(lying.id));
            where_.erase(lying.id);
        }
        columns_.erase(found);
    }
    for (const ObjectId character : characters) {
        static_cast<void>(take_held(character));
    }
    awake_.erase(column);
}

void Objects::put_over(ColumnObjects all, const std::vector<ObjectId>& characters) {
    drop_over(all.column, characters);
    Column& into = columns_[all.column];
    into.carrying = std::move(all.carrying);
    // One with ids to give is awake, as one that is restored is.
    if (!all.ids.empty()) {
        awake_.insert(all.column);
    }
    into.ids.restore(std::move(all.ids));
    for (Object& each : all.objects) {
        // What lies is over this column, or is not taken; and what is
        // here already, somewhere else, is here no longer.
        if (each.owner == 0) {
            each.place = world::normalized(each.place);
            if (column_of(each.place) != all.column) {
                continue;
            }
        }
        if (object(each.id) != nullptr) {
            static_cast<void>(take(each.id));
        }
        put(std::move(each));
    }
    drop_unheld();
    std::ranges::move(all.due, std::back_inserter(due_));
    for (Message& message : all.told) {
        told_.push_back({.column = all.column, .message = std::move(message)});
    }
}

std::uint64_t Objects::hash_over(std::uint64_t hash, world::Sector column,
                                 const std::vector<ObjectId>& characters) const {
    const ColumnObjects all = over(column, characters);
    hash = hash_bytes(hash, all.objects.size(), 4);
    for (const Object& object : all.objects) {
        hash = hash_object(hash, object, column);
    }
    hash = hash_values(hash, all.carrying, column);
    for (const IdRange& range : all.ids) {
        hash = hash_bytes(hash, range.first, 8);
        hash = hash_bytes(hash, range.end, 8);
    }
    hash = hash_bytes(hash, all.due.size(), 4);
    for (const Due& due : all.due) {
        hash = hash_bytes(hash, due.to, 8);
        hash = hash_message(hash, due.message, column);
    }
    hash = hash_bytes(hash, all.told.size(), 4);
    for (const Message& message : all.told) {
        hash = hash_message(hash, message, column);
    }
    return hash;
}

// A column goes to rest: what is over it is its keeper's, and what it
// had left of ids goes back. One that was not awake has only what has
// come to be over it since it rested.
void Objects::rest(world::Sector column) {
    Rested going = rested(column);
    for (const Object& each : going.objects) {
        where_.erase(each.id);
        holder_.erase(each.id);
        held_.erase(each.id);
    }
    allocator_.take_back(columns_.at(column).ids.give_back());
    columns_.erase(column);
    const bool whole = awake_.contains(column);
    if (whole || !going.objects.empty()) {
        keeper_->rest(std::move(going), whole);
    }
}

void Objects::wake(Rested rested) {
    // Whose each is, of those given that are not here already.
    std::map<ObjectId, const Object*> given;
    for (const Object& each : rested.objects) {
        if (object(each.id) == nullptr) {
            given.emplace(each.id, &each);
        }
    }
    // One is the column's if it lies over it, or what holds it is the
    // column's, all the way up: no further up than there are objects given.
    const auto here = [&](const Object* each) {
        for (std::size_t up = 0; up <= given.size() && each->owner != 0; ++up) {
            const auto owner = given.find(each->owner);
            if (owner == given.end()) {
                return false;
            }
            each = owner->second;
        }
        return each->owner == 0 && column_of(world::normalized(each->place)) == rested.column;
    };
    std::vector<ObjectId> sound;
    for (const auto& [id, each] : given) {
        if (here(each)) {
            sound.push_back(id);
        }
    }
    Column& into = columns_[rested.column];
    if (!rested.carrying.empty()) {
        into.carrying = std::move(rested.carrying);
    }
    for (Object& each : rested.objects) {
        const auto found = std::ranges::lower_bound(sound, each.id);
        if (found != sound.end() && *found == each.id) {
            sound.erase(found);
            each.place = each.owner == 0 ? world::normalized(each.place) : world::Position();
            put(std::move(each));
        }
    }
}

void Objects::tell(const world::Position& at, std::string what, Values with) {
    told_.push_back({
        .column = column_of(world::normalized(at)),
        .message = {.from = 0, .what = std::move(what), .with = std::move(with)},
    });
}

void Objects::lay(ObjectId id, const world::Position& at) {
    if (object(id) != nullptr) {
        Object laid = take(id);
        laid.owner = 0;
        laid.place = world::normalized(at);
        put(std::move(laid));
    }
}

std::vector<Object> Objects::holding(ObjectId by) const {
    // All that it holds, and all that those hold, all the way down.
    std::vector<Object> all;
    std::vector<ObjectId> holders = {by};
    for (std::size_t next = 0; next < holders.size(); ++next) {
        const auto found = held_.find(holders[next]);
        if (found == held_.end()) {
            continue;
        }
        for (const Object& each : found->second) {
            holders.push_back(each.id);
            all.push_back(each);
        }
    }
    std::ranges::sort(all, {}, &Object::id);
    return all;
}

std::vector<Object> Objects::take_held(ObjectId by) {
    std::vector<Object> all = holding(by);
    held_.erase(by);
    for (const Object& each : all) {
        holder_.erase(each.id);
        held_.erase(each.id);
    }
    return all;
}

void Objects::hold(ObjectId by, std::vector<Object> objects) {
    // Whose each is to be, of those given that are not here already.
    std::map<ObjectId, ObjectId> owners;
    for (const Object& each : objects) {
        if (each.id != by && object(each.id) == nullptr) {
            owners.emplace(each.id, each.owner);
        }
    }
    // One is the character's if what holds it is, all the way up: no
    // further up than there are objects given.
    const auto theirs = [&](ObjectId id) {
        for (std::size_t up = 0; up <= owners.size() && id != by; ++up) {
            const auto owner = owners.find(id);
            if (owner == owners.end()) {
                return false;
            }
            id = owner->second;
        }
        return id == by;
    };
    std::set<ObjectId> put_in;
    for (Object& each : objects) {
        if (owners.contains(each.id) && theirs(each.id) && put_in.insert(each.id).second) {
            each.place = {};
            each.velocity = {};
            put(std::move(each));
        }
    }
}

const Object* Objects::object(ObjectId id) const {
    const std::vector<Object>* objects = nullptr;
    if (const auto where = where_.find(id); where != where_.end()) {
        objects = &columns_.at(where->second).objects;
    } else if (const auto holder = holder_.find(id); holder != holder_.end()) {
        objects = &held_.at(holder->second);
    } else {
        return nullptr;
    }
    const auto at = std::ranges::lower_bound(*objects, id, {}, &Object::id);
    return at != objects->end() && at->id == id ? &*at : nullptr;
}

Object* Objects::object(ObjectId id) {
    return const_cast<Object*>(std::as_const(*this).object(id)); // NOLINT
}

const Seen* Objects::character(ObjectId id) const {
    const auto at = std::ranges::lower_bound(characters_, id, {}, &Seen::id);
    return at != characters_.end() && at->id == id ? &*at : nullptr;
}

// Where an object is: where it lies, or where what holds it is, all the way
// up. Nothing if that is a character that is not in.
const world::Position* Objects::place_of(const Object& object) const {
    const Object* each = &object;
    while (each->owner != 0) {
        if (const Seen* holder = character(each->owner)) {
            return &holder->place;
        }
        each = this->object(each->owner);
        if (each == nullptr) {
            return nullptr;
        }
    }
    return &each->place;
}

// Whether something is there to be changed, or to hold an object: a
// character that is in, or an object that is somewhere.
bool Objects::there(ObjectId id) const {
    if (character(id) != nullptr) {
        return true;
    }
    const Object* found = object(id);
    return found != nullptr && place_of(*found) != nullptr;
}

// Whether one object holds another, at any depth.
bool Objects::holds(ObjectId holder, ObjectId id) const {
    for (const Object* each = object(id); each != nullptr && each->owner != 0;
         each = object(each->owner)) {
        if (each->owner == holder) {
            return true;
        }
    }
    return false;
}

// Whether a column is another, or beside it, and awake: what a turn over
// the one may see of the other.
bool Objects::beside(world::Sector column, world::Sector other) const {
    return std::abs(column.x - other.x) <= 1 && std::abs(column.z - other.z) <= 1 &&
           awake_.contains(other);
}

void Objects::put(Object made) {
    std::vector<Object>* objects = nullptr;
    if (made.owner != 0) {
        holder_[made.id] = made.owner;
        objects = &held_[made.owner];
    } else {
        const world::Sector column = column_of(made.place);
        where_[made.id] = column;
        objects = &columns_[column].objects;
    }
    objects->insert(std::ranges::lower_bound(*objects, made.id, {}, &Object::id), std::move(made));
}

// Takes an object from where it is, to be put somewhere else or not at all:
// what it holds is still its own.
Object Objects::take(ObjectId id) {
    std::vector<Object>* objects = nullptr;
    if (const auto where = where_.find(id); where != where_.end()) {
        objects = &columns_.at(where->second).objects;
        where_.erase(where);
    } else {
        const auto holder = holder_.find(id);
        objects = &held_.at(holder->second);
        holder_.erase(holder);
    }
    const auto at = std::ranges::lower_bound(*objects, id, {}, &Object::id);
    Object taken = std::move(*at);
    objects->erase(at);
    // Whatever held it and holds nothing now is not kept as a holder.
    if (taken.owner != 0 && objects->empty()) {
        held_.erase(taken.owner);
    }
    return taken;
}

// An object is destroyed, and everything it holds, all the way down.
void Objects::destroy(ObjectId id) {
    if (object(id) == nullptr) {
        return;
    }
    static_cast<void>(take(id));
    static_cast<void>(take_held(id));
}

// Whatever is held by itself, by way of others, is not kept, nor what
// those hold: what is read from somewhere else is not taken on trust. A
// held object is held by something if going up from it comes to what is not
// itself held, in no more steps than there are objects held.
void Objects::drop_unheld() {
    std::vector<ObjectId> lost;
    for (const auto& [id, first] : holder_) {
        ObjectId owner = first;
        for (std::size_t up = 0; up < holder_.size() && holder_.contains(owner); ++up) {
            owner = holder_.at(owner);
        }
        if (holder_.contains(owner)) {
            lost.push_back(id);
        }
    }
    for (const ObjectId id : lost) {
        if (object(id) != nullptr) {
            static_cast<void>(take(id));
        }
    }
}

// Whether what a turn asked for can all be done: every object it changes
// is there, and no turn before it in this tick has changed it; and
// whatever is to hold an object is there, and is not held by that object.
bool Objects::can(const Asked& asked) const {
    // What the turn itself makes may hold what it makes after.
    std::vector<ObjectId> made;
    // Only what is over the turn's own column or one beside it: what is
    // further off may be over a column that someone who takes this turn
    // too does not hold.
    const auto changes = [&](ObjectId id) {
        return object(id) != nullptr && there(id) && !changed_.contains(id) &&
               within_reach(asked.column, id);
    };
    const auto holder = [&](ObjectId by) {
        return (there(by) && within_reach(asked.column, by)) ||
               std::ranges::find(made, by) != made.end();
    };
    const auto lies = [&](const world::Position& place) {
        return reaches(asked.column, column_of(world::normalized(place)));
    };
    // Whether something may be given to where it is asked to be.
    const auto given = [&](const Give& give) {
        if (const ObjectId* to = std::get_if<ObjectId>(&give.where)) {
            return *to != give.id && holder(*to) && !holds(give.id, *to);
        }
        return lies(std::get<world::Position>(give.where));
    };
    const auto each = [&](const auto& step) {
        if (const Carry* carry = std::get_if<Carry>(&step)) {
            return carry->id == 0 || changes(carry->id);
        }
        if (const Give* give = std::get_if<Give>(&step)) {
            return changes(give->id) && given(*give);
        }
        if (const Destroy* destroyed = std::get_if<Destroy>(&step)) {
            return changes(destroyed->id);
        }
        if (const Object* making = std::get_if<Object>(&step)) {
            const bool may = making->owner != 0 ? holder(making->owner) : lies(making->place);
            made.push_back(making->id);
            return may;
        }
        return true;
    };
    return std::ranges::all_of(asked.steps, each);
}

// Does what a turn asked for.
void Objects::done(Asked asked) {
    for (auto& step : asked.steps) {
        if (Carry* carry = std::get_if<Carry>(&step)) {
            if (carry->id == 0) {
                set_value(columns_[asked.column].carrying, carry->name, std::move(carry->value));
            } else if (Object* found = object(carry->id)) {
                set_value(found->carrying, carry->name, std::move(carry->value));
                changed_.insert(carry->id);
            }
        } else if (const Give* give = std::get_if<Give>(&step)) {
            // Destroyed already, by this same turn, is not given.
            if (object(give->id) == nullptr) {
                continue;
            }
            Object given = take(give->id);
            if (const world::Position* place = std::get_if<world::Position>(&give->where)) {
                given.owner = 0;
                given.place = world::normalized(*place);
            } else {
                given.owner = std::get<ObjectId>(give->where);
                given.place = {};
                given.velocity = {};
            }
            put(std::move(given));
            changed_.insert(give->id);
        } else if (const Destroy* destroyed = std::get_if<Destroy>(&step)) {
            destroy(destroyed->id);
            changed_.insert(destroyed->id);
        } else if (Object* made = std::get_if<Object>(&step)) {
            put(std::move(*made));
        } else if (Due* said = std::get_if<Due>(&step)) {
            if (const std::optional<world::Sector> to = home(said->to); to && *to != asked.column) {
                crossed_.emplace_back(asked.column, *to);
            }
            sent_.push_back(std::move(*said));
        } else if (ToWorld* to_world = std::get_if<ToWorld>(&step)) {
            said_.push_back(std::move(to_world->message));
        }
    }
}

void Objects::begin(std::vector<Seen> characters) {
    characters_ = std::move(characters);
    std::ranges::sort(characters_, {}, &Seen::id);
    crossed_.clear();
    said_.clear();
    std::set<world::Sector> awake = waking(characters_);
    partitions_hearing_.clear();
    for (Told& told : std::exchange(told_, {})) {
        partitions_hearing_[told.column].push_back(std::move(told.message));
    }
    // What is no longer awake goes to rest, and what has come to be over a
    // column at rest with it; what is newly awake is asked of whoever
    // keeps it; and what is awake has ids enough for the tick. Lowest
    // column first, so that every machine does the same.
    std::vector<world::Sector> resting;
    for (const auto& [column, each] : columns_) {
        if (!awake.contains(column)) {
            resting.push_back(column);
        }
    }
    for (const world::Sector column : resting) {
        rest(column);
    }
    for (const world::Sector column : awake) {
        if (!awake_.contains(column)) {
            Rested kept = keeper_->wake(column);
            if (!kept.carrying.empty() || !kept.objects.empty()) {
                kept.column = column;
                wake(std::move(kept));
            }
        }
    }
    awake_ = std::move(awake);
    // One that follows is given its ids by the one it follows, which
    // tells of each range it hands out.
    for (const world::Sector column : awake_) {
        if (given_ids_) {
            continue;
        }
        if (const std::optional<IdRange> range = allocator_.refill(columns_[column].ids);
            range && granted_) {
            granted_(column, *range);
        }
    }
    // What was said is heard by whoever is still there to have a turn.
    hearing_.clear();
    for (Due& due : std::exchange(due_, {})) {
        if (character(due.to) != nullptr || where_.contains(due.to)) {
            hearing_[due.to].push_back(std::move(due.message));
        }
    }
}

namespace {

// The way from where a character reaches from, its feet being at a place,
// to the nearest of an object that lies.
world::Vec3 reached(const world::Position& feet, const Object& object) {
    world::Vec3 to = world::from_to(world::moved(feet, {0.0F, kUseFrom, 0.0F}), object.place);
    const Value* box = value_of(object.carrying, kBox);
    if (const auto* size = box != nullptr ? std::get_if<world::Vec3>(box) : nullptr) {
        // From the lowest corner to the point of the box that is nearest.
        const auto nearest = [](float low, float along) {
            return std::clamp(0.0F, low, low + std::max(along, 0.0F));
        };
        to = {nearest(to.x, size->x), nearest(to.y, size->y), nearest(to.z, size->z)};
    }
    return to;
}

} // namespace

std::optional<ObjectId> Objects::to_use(const world::Position& feet, world::Vec3 facing) const {
    // This near, seen from above, it is at the feet, whichever way they
    // face.
    constexpr float kAtFeet = 0.5F;
    std::optional<ObjectId> found;
    float nearest = kUseReach;
    const world::Sector over = column_of(world::normalized(feet));
    for (const auto& [column, each] : columns_) {
        if (!beside(over, column)) {
            continue;
        }
        for (const Object& object : each.objects) {
            const world::Vec3 to = reached(feet, object);
            const float off = length(to);
            const bool behind =
                std::hypot(to.x, to.z) > kAtFeet && (to.x * facing.x) + (to.z * facing.z) < 0.0F;
            if (behind || off > nearest || (found && off == nearest)) {
                continue;
            }
            const auto kind = kinds_.find(object.kind);
            if (kind != kinds_.end() && kind->second->usable()) {
                found = object.id;
                nearest = off;
            }
        }
    }
    return found;
}

// The turn of an object that is used: none, if it is not there to be, or
// what it is used with is not in the character's hands.
void Objects::take_use(const Use& use) {
    const Seen* who = character(use.who);
    const Object* used = object(use.object);
    const Object* with = object(use.with);
    if (who == nullptr || used == nullptr ||
        (use.with != 0 && (with == nullptr || with->owner != use.who || with == used))) {
        return;
    }
    const bool lies = used->owner == 0;
    if (lies ? !beside(column_of(who->place), column_of(used->place)) ||
                   length(reached(who->place, *used)) > kUseReach
             : used->owner != use.who) {
        return;
    }
    const auto kind = kinds_.find(used->kind);
    if (kind != kinds_.end() && kind->second->usable()) {
        const world::Position& place = lies ? used->place : who->place;
        Taking turn(*this, column_of(place), used->id, &place);
        kind->second->used(turn, use.who, use.with);
    }
}

void Objects::take_turns(const std::vector<Use>& uses, const std::vector<Drop>& drops) {
    for (const Use& use : uses) {
        take_use(use);
    }
    for (const Drop& drop : drops) {
        const Seen* who = character(drop.who);
        const Object* held = object(drop.object);
        if (who != nullptr && held != nullptr && held->owner == drop.who) {
            asked_.push_back({
                .column = column_of(who->place),
                .steps = {Give{.id = drop.object, .where = drop.at}},
            });
        }
    }
    const auto partition = kinds_.find(kPartitionKind);
    for (const world::Sector column : awake_) {
        if (partition != kinds_.end()) {
            Taking turn(*this, column, 0, nullptr);
            partition->second->step(turn);
        }
        // Nothing joins or leaves the objects while turns are taken.
        for (const Object& each : columns_[column].objects) {
            const auto kind = kinds_.find(each.kind);
            if (kind != kinds_.end()) {
                Taking turn(*this, column, each.id, &each.place);
                kind->second->step(turn);
            }
        }
    }
}

void Objects::end() {
    // Each turn's, in the order they were taken: all of it or none.
    changed_.clear();
    for (Asked& asked : std::exchange(asked_, {})) {
        if (can(asked)) {
            done(std::move(asked));
        }
    }
    changed_.clear();
    // What was said is heard in the order of who said it, and of each in
    // the order they said it.
    std::ranges::stable_sort(sent_, {}, [](const Due& each) { return each.message.from; });
    for (Due& sent : std::exchange(sent_, {})) {
        if (object(sent.to) != nullptr || character(sent.to) != nullptr) {
            due_.push_back(std::move(sent));
        }
    }
    hearing_.clear();
    partitions_hearing_.clear();
    going_.clear();
}

std::vector<std::pair<ObjectId, world::Position>> Objects::walking() const {
    std::vector<std::pair<ObjectId, world::Position>> walking;
    for (const world::Sector column : awake_) {
        const auto found = columns_.find(column);
        if (found == columns_.end()) {
            continue;
        }
        for (const Object& object : found->second.objects) {
            const Value* walks = value_of(object.carrying, kWalks);
            if (const bool* truth = walks != nullptr ? std::get_if<bool>(walks) : nullptr;
                truth != nullptr && *truth) {
                walking.emplace_back(object.id, object.place);
            }
        }
    }
    std::ranges::sort(walking, {}, [](const auto& each) { return each.first; });
    return walking;
}

world::Vec3 Objects::going(ObjectId id) const {
    const auto found = going_.find(id);
    return found == going_.end() ? world::Vec3() : found->second;
}

void Objects::moved(ObjectId id, const world::Position& place, world::Vec3 velocity) {
    // One that has been given to be held has no body to follow.
    Object* found = where_.contains(id) ? object(id) : nullptr;
    if (found == nullptr) {
        return;
    }
    found->velocity = velocity;
    const world::Position at = world::normalized(place);
    const world::Sector from = column_of(found->place);
    if (column_of(at) == from) {
        found->place = at;
        return;
    }
    // Over another column now: it is that column's.
    Object moving = take(id);
    moving.place = at;
    put(std::move(moving));
}

std::vector<Still> Objects::stills_near(world::Sector column) const {
    std::vector<Still> stills;
    for (std::int32_t south = -1; south <= 1; ++south) {
        for (std::int32_t east = -1; east <= 1; ++east) {
            const auto found = columns_.find({column.x + east, 0, column.z + south});
            if (found == columns_.end()) {
                continue;
            }
            for (const Object& object : found->second.objects) {
                const Value* box = value_of(object.carrying, kBox);
                if (const auto* size = box != nullptr ? std::get_if<world::Vec3>(box) : nullptr) {
                    stills.push_back({.id = object.id, .low = object.place, .size = *size});
                }
            }
        }
    }
    std::ranges::sort(stills, {}, &Still::id);
    return stills;
}

namespace {

Seen seen_of(const Object& object) {
    return {
        .id = object.id,
        .kind = object.kind,
        .owner = object.owner,
        .place = object.place,
        .velocity = object.velocity,
    };
}

} // namespace

std::vector<Seen> Objects::all() const {
    std::vector<Seen> all;
    for (const auto& [column, kept] : columns_) {
        std::ranges::transform(kept.objects, std::back_inserter(all), seen_of);
    }
    for (const auto& [holder, objects] : held_) {
        std::ranges::transform(objects, std::back_inserter(all), seen_of);
    }
    std::ranges::sort(all, {}, &Seen::id);
    return all;
}

std::vector<Seen> Objects::held(ObjectId by) const {
    std::vector<Seen> held;
    if (const auto found = held_.find(by); found != held_.end()) {
        std::ranges::transform(found->second, std::back_inserter(held), seen_of);
    }
    return held;
}

const Value* Objects::carried(ObjectId id, std::string_view name) const {
    const Object* found = object(id);
    return found != nullptr ? value_of(found->carrying, name) : nullptr;
}

ObjectsKept Objects::save() const {
    ObjectsKept kept;
    for (const auto& [column, each] : columns_) {
        kept.objects.insert(kept.objects.end(), each.objects.begin(), each.objects.end());
        if (!each.carrying.empty() || !each.ids.ranges().empty()) {
            kept.columns.push_back(
                {.column = column, .carrying = each.carrying, .ids = each.ids.ranges()});
        }
    }
    for (const auto& [holder, objects] : held_) {
        kept.objects.insert(kept.objects.end(), objects.begin(), objects.end());
    }
    std::ranges::sort(kept.objects, {}, &Object::id);
    kept.due = due_;
    kept.told = told_;
    kept.next_id = allocator_.next();
    kept.free_ids = allocator_.free();
    return kept;
}

void Objects::restore(const ObjectsKept& kept) {
    columns_.clear();
    where_.clear();
    held_.clear();
    holder_.clear();
    awake_.clear();
    for (const Object& object : kept.objects) {
        put(object);
    }
    for (const ColumnKept& column : kept.columns) {
        Column& into = columns_[column.column];
        into.carrying = column.carrying;
        into.ids.restore(column.ids);
        // One with ids to give was awake, and gives them back as it rests.
        if (!column.ids.empty()) {
            awake_.insert(column.column);
        }
    }
    drop_unheld();
    due_ = kept.due;
    told_ = kept.told;
    allocator_.restore(kept.next_id, kept.free_ids);
    hearing_.clear();
    partitions_hearing_.clear();
    asked_.clear();
    sent_.clear();
    going_.clear();
}

} // namespace sim
