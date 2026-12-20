#include "sim/things.h"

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

constexpr std::uint64_t kFnvPrime = 0x100000001b3ULL;

std::uint64_t hash_bytes(std::uint64_t hash, std::uint64_t value, unsigned byte_count) {
    for (unsigned i = 0; i < byte_count; ++i) {
        hash ^= (value >> (8U * i)) & 0xffU;
        hash *= kFnvPrime;
    }
    return hash;
}

std::uint64_t hash_text(std::uint64_t hash, std::string_view text) {
    hash = hash_bytes(hash, text.size(), 4);
    for (const char c : text) {
        hash = hash_bytes(hash, static_cast<unsigned char>(c), 1);
    }
    return hash;
}

std::uint64_t hash_metres(std::uint64_t hash, world::Vec3 value) {
    hash = hash_bytes(hash, std::bit_cast<std::uint32_t>(value.x), 4);
    hash = hash_bytes(hash, std::bit_cast<std::uint32_t>(value.y), 4);
    return hash_bytes(hash, std::bit_cast<std::uint32_t>(value.z), 4);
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

std::uint64_t hash_thing(std::uint64_t hash, const Thing& thing, world::Sector from) {
    hash = hash_bytes(hash, thing.id, 8);
    hash = hash_text(hash, thing.kind);
    hash = hash_bytes(hash, thing.owner, 8);
    // One that is held is nowhere of its own.
    if (thing.owner == 0) {
        hash = hash_place(hash, thing.place, from);
    }
    hash = hash_metres(hash, thing.velocity);
    return hash_values(hash, thing.carrying, from);
}

world::Sector column_of(const world::Position& place) {
    return {place.sector.x, 0, place.sector.z};
}

float length(world::Vec3 metres) {
    return std::sqrt((metres.x * metres.x) + (metres.y * metres.y) + (metres.z * metres.z));
}

} // namespace

// A turn: of a thing, of a partition's own rule (which has no thing, and
// is nought), or of a character. What it asks for is kept until it is
// over, and done as the tick ends.
class Things::Taking final : public Turn {
public:
    // One turn is taken at a time: what this one asks for is the last of
    // what has been asked in the tick.
    Taking(Things& things, world::Sector column, ThingId self, const world::Position* place)
        : things_(things), column_(column), self_(self), place_(place),
          asked_(things.asked_.size()) {
        things_.asked_.push_back({.column = column, .steps = {}});
    }

    [[nodiscard]] ThingId self() const override {
        return self_;
    }

    [[nodiscard]] std::optional<Seen> seen(ThingId id) const override {
        if (const Seen* character = things_.character(id)) {
            return beside(character->place) ? std::optional(*character) : std::nullopt;
        }
        const Thing* thing = visible(id);
        if (thing == nullptr) {
            return std::nullopt;
        }
        return Seen{
            .id = thing->id,
            .kind = thing->kind,
            .owner = thing->owner,
            .place = *things_.place_of(*thing),
            .velocity = thing->velocity,
        };
    }

    [[nodiscard]] const Value* carried(ThingId id, std::string_view name) const override {
        // What this turn has asked to be carried is what it reads.
        for (const auto& step : steps() | std::views::reverse) {
            const Carry* carry = std::get_if<Carry>(&step);
            if (carry != nullptr && carry->id == id && carry->name == name) {
                return std::holds_alternative<std::monostate>(carry->value) ? nullptr
                                                                            : &carry->value;
            }
        }
        if (id == 0) {
            const auto column = things_.columns_.find(column_);
            return self_ == 0 && column != things_.columns_.end()
                       ? value_of(column->second.carrying, name)
                       : nullptr;
        }
        const Thing* thing = visible(id);
        return thing != nullptr ? value_of(thing->carrying, name) : nullptr;
    }

    [[nodiscard]] std::vector<ThingId> near(float reach) const override {
        std::vector<ThingId> near;
        const auto within = [&](ThingId id, const world::Position& place) {
            if (id == self_) {
                return;
            }
            // A partition's own rule has everything over its column.
            if (place_ == nullptr ? column_of(place) == column_
                                  : length(world::from_to(*place_, place)) <= reach) {
                near.push_back(id);
            }
        };
        for (const world::Sector column : things_.awake_) {
            const auto found = things_.columns_.find(column);
            if (found == things_.columns_.end() || !things_.beside(column_, column)) {
                continue;
            }
            for (const Thing& thing : found->second.things) {
                within(thing.id, thing.place);
            }
        }
        for (const Seen& character : things_.characters_) {
            if (beside(character.place)) {
                within(character.id, character.place);
            }
        }
        std::ranges::sort(near);
        return near;
    }

    [[nodiscard]] world::Vec3 toward(ThingId other) const override {
        const std::optional<Seen> there = seen(other);
        return place_ != nullptr && there ? world::from_to(*place_, there->place) : world::Vec3();
    }

    [[nodiscard]] std::vector<ThingId> held(ThingId by) const override {
        std::vector<ThingId> held;
        const auto found = things_.held_.find(by);
        if (found != things_.held_.end() && seen(by)) {
            for (const Thing& thing : found->second) {
                held.push_back(thing.id);
            }
        }
        return held;
    }

    [[nodiscard]] const std::vector<Message>& messages() const override {
        static const std::vector<Message> none;
        if (self_ == 0) {
            const auto heard = things_.partitions_hearing_.find(column_);
            return heard == things_.partitions_hearing_.end() ? none : heard->second;
        }
        const auto heard = things_.hearing_.find(self_);
        return heard == things_.hearing_.end() ? none : heard->second;
    }

    void carry(ThingId id, std::string_view name, Value value) override {
        // Nought is the partition, in its own turn, and nothing in another.
        if (id != 0 || self_ == 0) {
            steps().emplace_back(
                Carry{.id = id, .name = std::string(name), .value = std::move(value)});
        }
    }

    void give(ThingId id, const Where& where) override {
        steps().emplace_back(Give{.id = id, .where = where});
    }

    ThingId make(std::string_view kind, const Where& where, Values carrying) override {
        if (!things_.kinds_.contains(kind)) {
            return 0;
        }
        const ThingId id = things_.columns_[column_].ids.take();
        if (id != 0) {
            const world::Position* place = std::get_if<world::Position>(&where);
            steps().emplace_back(Thing{
                .id = id,
                .kind = std::string(kind),
                .owner = place != nullptr ? 0 : std::get<ThingId>(where),
                .place = place != nullptr ? world::normalized(*place) : world::Position(),
                .carrying = std::move(carrying),
                .velocity = {},
            });
        }
        return id;
    }

    void destroy(ThingId id) override {
        steps().emplace_back(Destroy{.id = id});
    }

    void send(ThingId to, std::string what, Values with) override {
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
        if (self_ != 0 && things_.thing(self_) != nullptr) {
            things_.going_[self_] = velocity;
        }
    }

private:
    // Whether a place is over a column this turn may see into.
    [[nodiscard]] bool beside(const world::Position& place) const {
        return things_.beside(column_, column_of(place));
    }

    // A thing this turn may see: one that lies over a column it may see
    // into, or is held by what is there.
    [[nodiscard]] const Thing* visible(ThingId id) const {
        const Thing* thing = things_.thing(id);
        const world::Position* place = thing != nullptr ? things_.place_of(*thing) : nullptr;
        return place != nullptr && beside(*place) ? thing : nullptr;
    }

    // What this turn has asked for so far.
    [[nodiscard]] Steps& steps() {
        return things_.asked_[asked_].steps;
    }
    [[nodiscard]] const Steps& steps() const {
        return things_.asked_[asked_].steps;
    }

    Things& things_;
    world::Sector column_;
    ThingId self_;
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
        return found == resting_.end() ? Rested{.column = column, .carrying = {}, .things = {}}
                                       : found->second;
    }

    void rest(Rested rested, bool whole) override {
        Rested& kept = resting_[rested.column];
        if (whole) {
            kept = std::move(rested);
            return;
        }
        kept.column = rested.column;
        std::ranges::move(rested.things, std::back_inserter(kept.things));
        std::ranges::sort(kept.things, {}, &Thing::id);
    }

private:
    std::map<world::Sector, Rested> resting_;
};

class Nobody final : public Keeper {
public:
    [[nodiscard]] Rested wake(world::Sector column) override {
        return {.column = column, .carrying = {}, .things = {}};
    }
    void rest(Rested /*rested*/, bool /*whole*/) override {}
};

} // namespace

Keeper& nobody() {
    static Nobody nobody;
    return nobody;
}

ThingsKept at_rest(ThingsKept kept) {
    IdAllocator allocator;
    allocator.restore(kept.next_id, std::move(kept.free_ids));
    for (const ColumnKept& column : kept.columns) {
        allocator.take_back(column.ids);
    }
    kept.things.clear();
    kept.columns.clear();
    kept.due.clear();
    kept.next_id = allocator.next();
    kept.free_ids = allocator.free();
    return kept;
}

Things::Things(Kinds kinds)
    : kinds_(std::move(kinds)), own_(std::make_unique<Remembering>()), keeper_(own_.get()) {}

Things::~Things() = default;

void Things::kept_by(Keeper& keeper) {
    keeper_ = &keeper;
}

// What is over a column, as it would go to rest: the things that lie over
// it, and all that each holds.
Rested Things::rested(world::Sector column) const {
    Rested rested{.column = column, .carrying = {}, .things = {}};
    const auto found = columns_.find(column);
    if (found == columns_.end()) {
        return rested;
    }
    rested.carrying = found->second.carrying;
    for (const Thing& lying : found->second.things) {
        rested.things.push_back(lying);
        std::ranges::move(holding(lying.id), std::back_inserter(rested.things));
    }
    std::ranges::sort(rested.things, {}, &Thing::id);
    return rested;
}

std::vector<Rested> Things::columns() const {
    std::vector<Rested> all;
    for (const auto& [column, each] : columns_) {
        if (!each.carrying.empty() || !each.things.empty()) {
            all.push_back(rested(column));
        }
    }
    return all;
}

void Things::given_ids() {
    given_ids_ = true;
}

void Things::grant(world::Sector column, IdRange range) {
    columns_[column].ids.add(range);
}

void Things::granting(std::function<void(world::Sector, IdRange)> granted) {
    granted_ = std::move(granted);
}

std::set<world::Sector> Things::waking(const std::vector<Seen>& characters) const {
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

std::vector<world::Sector> Things::occupied() const {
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

// What holds a thing, all the way up: itself, if nothing holds it; and
// nought of one that is held by itself, by way of others.
ThingId Things::top(ThingId id) const {
    for (std::size_t up = 0; up <= holder_.size(); ++up) {
        const auto holder = holder_.find(id);
        if (holder == holder_.end()) {
            return id;
        }
        id = holder->second;
    }
    return 0;
}

// Whether a thing or a character is over a column: it lies over it, or is
// one of the characters over it, or what holds it does or is, all the way
// up.
bool Things::is_over(ThingId id, world::Sector column,
                     const std::vector<ThingId>& characters) const {
    const ThingId top = this->top(id);
    if (const auto where = where_.find(top); where != where_.end()) {
        return where->second == column;
    }
    return std::ranges::find(characters, top) != characters.end();
}

// The column a thing or a character is over, as the tick began, if it is
// anywhere.
std::optional<world::Sector> Things::home(ThingId id) const {
    if (const Seen* seen = character(id)) {
        return column_of(seen->place);
    }
    const Thing* found = thing(id);
    const world::Position* place = found != nullptr ? place_of(*found) : nullptr;
    return place != nullptr ? std::optional(column_of(*place)) : std::nullopt;
}

namespace {

// Whether a column is another or beside it.
bool reaches(world::Sector column, world::Sector other) {
    return std::abs(column.x - other.x) <= 1 && std::abs(column.z - other.z) <= 1;
}

} // namespace

// Whether a thing or a character is where a turn taken over a column may
// change it: over that column or one beside it.
bool Things::within_reach(world::Sector column, ThingId id) const {
    const std::optional<world::Sector> over = home(id);
    return over && reaches(column, *over);
}

ColumnThings Things::over(world::Sector column, const std::vector<ThingId>& characters) const {
    ColumnThings all{
        .column = column,
        .carrying = {},
        .ids = {},
        .things = {},
        .due = {},
        .told = {},
    };
    if (const auto found = columns_.find(column); found != columns_.end()) {
        all.carrying = found->second.carrying;
        all.ids = found->second.ids.ranges();
        for (const Thing& lying : found->second.things) {
            all.things.push_back(lying);
            std::ranges::move(holding(lying.id), std::back_inserter(all.things));
        }
    }
    for (const ThingId character : characters) {
        std::ranges::move(holding(character), std::back_inserter(all.things));
    }
    std::ranges::sort(all.things, {}, &Thing::id);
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

void Things::drop_over(world::Sector column, const std::vector<ThingId>& characters) {
    std::erase_if(due_, [&](const Due& due) { return is_over(due.to, column, characters); });
    std::erase_if(told_, [&](const Told& told) { return told.column == column; });
    if (const auto found = columns_.find(column); found != columns_.end()) {
        for (const Thing& lying : found->second.things) {
            static_cast<void>(take_held(lying.id));
            where_.erase(lying.id);
        }
        columns_.erase(found);
    }
    for (const ThingId character : characters) {
        static_cast<void>(take_held(character));
    }
    awake_.erase(column);
}

void Things::put_over(ColumnThings all, const std::vector<ThingId>& characters) {
    drop_over(all.column, characters);
    Column& into = columns_[all.column];
    into.carrying = std::move(all.carrying);
    // One with ids to give is awake, as one that is restored is.
    if (!all.ids.empty()) {
        awake_.insert(all.column);
    }
    into.ids.restore(std::move(all.ids));
    for (Thing& each : all.things) {
        // What lies is over this column, or is not taken; and what is
        // here already, somewhere else, is here no longer.
        if (each.owner == 0) {
            each.place = world::normalized(each.place);
            if (column_of(each.place) != all.column) {
                continue;
            }
        }
        if (thing(each.id) != nullptr) {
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

std::uint64_t Things::hash_over(std::uint64_t hash, world::Sector column,
                                const std::vector<ThingId>& characters) const {
    const ColumnThings all = over(column, characters);
    hash = hash_bytes(hash, all.things.size(), 4);
    for (const Thing& thing : all.things) {
        hash = hash_thing(hash, thing, column);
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
void Things::rest(world::Sector column) {
    Rested going = rested(column);
    for (const Thing& each : going.things) {
        where_.erase(each.id);
        holder_.erase(each.id);
        held_.erase(each.id);
    }
    allocator_.take_back(columns_.at(column).ids.give_back());
    columns_.erase(column);
    const bool whole = awake_.contains(column);
    if (whole || !going.things.empty()) {
        keeper_->rest(std::move(going), whole);
    }
}

void Things::wake(Rested rested) {
    // Whose each is, of those given that are not here already.
    std::map<ThingId, const Thing*> given;
    for (const Thing& each : rested.things) {
        if (thing(each.id) == nullptr) {
            given.emplace(each.id, &each);
        }
    }
    // One is the column's if it lies over it, or what holds it is the
    // column's, all the way up: no further up than there are things given.
    const auto here = [&](const Thing* each) {
        for (std::size_t up = 0; up <= given.size() && each->owner != 0; ++up) {
            const auto owner = given.find(each->owner);
            if (owner == given.end()) {
                return false;
            }
            each = owner->second;
        }
        return each->owner == 0 && column_of(world::normalized(each->place)) == rested.column;
    };
    std::vector<ThingId> sound;
    for (const auto& [id, each] : given) {
        if (here(each)) {
            sound.push_back(id);
        }
    }
    Column& into = columns_[rested.column];
    if (!rested.carrying.empty()) {
        into.carrying = std::move(rested.carrying);
    }
    for (Thing& each : rested.things) {
        const auto found = std::ranges::lower_bound(sound, each.id);
        if (found != sound.end() && *found == each.id) {
            sound.erase(found);
            each.place = each.owner == 0 ? world::normalized(each.place) : world::Position();
            put(std::move(each));
        }
    }
}

void Things::tell(const world::Position& at, std::string what, Values with) {
    told_.push_back({
        .column = column_of(world::normalized(at)),
        .message = {.from = 0, .what = std::move(what), .with = std::move(with)},
    });
}

void Things::lay(ThingId id, const world::Position& at) {
    if (thing(id) != nullptr) {
        Thing laid = take(id);
        laid.owner = 0;
        laid.place = world::normalized(at);
        put(std::move(laid));
    }
}

std::vector<Thing> Things::holding(ThingId by) const {
    // All that it holds, and all that those hold, all the way down.
    std::vector<Thing> all;
    std::vector<ThingId> holders = {by};
    for (std::size_t next = 0; next < holders.size(); ++next) {
        const auto found = held_.find(holders[next]);
        if (found == held_.end()) {
            continue;
        }
        for (const Thing& each : found->second) {
            holders.push_back(each.id);
            all.push_back(each);
        }
    }
    std::ranges::sort(all, {}, &Thing::id);
    return all;
}

std::vector<Thing> Things::take_held(ThingId by) {
    std::vector<Thing> all = holding(by);
    held_.erase(by);
    for (const Thing& each : all) {
        holder_.erase(each.id);
        held_.erase(each.id);
    }
    return all;
}

void Things::hold(ThingId by, std::vector<Thing> things) {
    // Whose each is to be, of those given that are not here already.
    std::map<ThingId, ThingId> owners;
    for (const Thing& each : things) {
        if (each.id != by && thing(each.id) == nullptr) {
            owners.emplace(each.id, each.owner);
        }
    }
    // One is the character's if what holds it is, all the way up: no
    // further up than there are things given.
    const auto theirs = [&](ThingId id) {
        for (std::size_t up = 0; up <= owners.size() && id != by; ++up) {
            const auto owner = owners.find(id);
            if (owner == owners.end()) {
                return false;
            }
            id = owner->second;
        }
        return id == by;
    };
    std::set<ThingId> put_in;
    for (Thing& each : things) {
        if (owners.contains(each.id) && theirs(each.id) && put_in.insert(each.id).second) {
            each.place = {};
            each.velocity = {};
            put(std::move(each));
        }
    }
}

const Thing* Things::thing(ThingId id) const {
    const std::vector<Thing>* things = nullptr;
    if (const auto where = where_.find(id); where != where_.end()) {
        things = &columns_.at(where->second).things;
    } else if (const auto holder = holder_.find(id); holder != holder_.end()) {
        things = &held_.at(holder->second);
    } else {
        return nullptr;
    }
    const auto at = std::ranges::lower_bound(*things, id, {}, &Thing::id);
    return at != things->end() && at->id == id ? &*at : nullptr;
}

Thing* Things::thing(ThingId id) {
    return const_cast<Thing*>(std::as_const(*this).thing(id)); // NOLINT
}

const Seen* Things::character(ThingId id) const {
    const auto at = std::ranges::lower_bound(characters_, id, {}, &Seen::id);
    return at != characters_.end() && at->id == id ? &*at : nullptr;
}

// Where a thing is: where it lies, or where what holds it is, all the way
// up. Nothing if that is a character that is not in.
const world::Position* Things::place_of(const Thing& thing) const {
    const Thing* each = &thing;
    while (each->owner != 0) {
        if (const Seen* holder = character(each->owner)) {
            return &holder->place;
        }
        each = this->thing(each->owner);
        if (each == nullptr) {
            return nullptr;
        }
    }
    return &each->place;
}

// Whether something is there to be changed, or to hold a thing: a
// character that is in, or a thing that is somewhere.
bool Things::there(ThingId id) const {
    if (character(id) != nullptr) {
        return true;
    }
    const Thing* found = thing(id);
    return found != nullptr && place_of(*found) != nullptr;
}

// Whether one thing holds another, at any depth.
bool Things::holds(ThingId holder, ThingId id) const {
    for (const Thing* each = thing(id); each != nullptr && each->owner != 0;
         each = thing(each->owner)) {
        if (each->owner == holder) {
            return true;
        }
    }
    return false;
}

// Whether a column is another, or beside it, and awake: what a turn over
// the one may see of the other.
bool Things::beside(world::Sector column, world::Sector other) const {
    return std::abs(column.x - other.x) <= 1 && std::abs(column.z - other.z) <= 1 &&
           awake_.contains(other);
}

void Things::put(Thing made) {
    std::vector<Thing>* things = nullptr;
    if (made.owner != 0) {
        holder_[made.id] = made.owner;
        things = &held_[made.owner];
    } else {
        const world::Sector column = column_of(made.place);
        where_[made.id] = column;
        things = &columns_[column].things;
    }
    things->insert(std::ranges::lower_bound(*things, made.id, {}, &Thing::id), std::move(made));
}

// Takes a thing from where it is, to be put somewhere else or not at all:
// what it holds is still its own.
Thing Things::take(ThingId id) {
    std::vector<Thing>* things = nullptr;
    if (const auto where = where_.find(id); where != where_.end()) {
        things = &columns_.at(where->second).things;
        where_.erase(where);
    } else {
        const auto holder = holder_.find(id);
        things = &held_.at(holder->second);
        holder_.erase(holder);
    }
    const auto at = std::ranges::lower_bound(*things, id, {}, &Thing::id);
    Thing taken = std::move(*at);
    things->erase(at);
    // Whatever held it and holds nothing now is not kept as a holder.
    if (taken.owner != 0 && things->empty()) {
        held_.erase(taken.owner);
    }
    return taken;
}

// A thing is destroyed, and everything it holds, all the way down.
void Things::destroy(ThingId id) {
    if (thing(id) == nullptr) {
        return;
    }
    static_cast<void>(take(id));
    static_cast<void>(take_held(id));
}

// Whatever is held by itself, by way of others, is not kept, nor what
// those hold: what is read from somewhere else is not taken on trust. A
// held thing is held by something if going up from it comes to what is not
// itself held, in no more steps than there are things held.
void Things::drop_unheld() {
    std::vector<ThingId> lost;
    for (const auto& [id, first] : holder_) {
        ThingId owner = first;
        for (std::size_t up = 0; up < holder_.size() && holder_.contains(owner); ++up) {
            owner = holder_.at(owner);
        }
        if (holder_.contains(owner)) {
            lost.push_back(id);
        }
    }
    for (const ThingId id : lost) {
        if (thing(id) != nullptr) {
            static_cast<void>(take(id));
        }
    }
}

// Whether what a turn asked for can all be done: every thing it changes
// is there, and no turn before it in this tick has changed it; and
// whatever is to hold a thing is there, and is not held by that thing.
bool Things::can(const Asked& asked) const {
    // What the turn itself makes may hold what it makes after.
    std::vector<ThingId> made;
    // Only what is over the turn's own column or one beside it: what is
    // further off may be over a column that someone who takes this turn
    // too does not hold.
    const auto changes = [&](ThingId id) {
        return thing(id) != nullptr && there(id) && !changed_.contains(id) &&
               within_reach(asked.column, id);
    };
    const auto holder = [&](ThingId by) {
        return (there(by) && within_reach(asked.column, by)) ||
               std::ranges::find(made, by) != made.end();
    };
    const auto lies = [&](const world::Position& place) {
        return reaches(asked.column, column_of(world::normalized(place)));
    };
    // Whether something may be given to where it is asked to be.
    const auto given = [&](const Give& give) {
        if (const ThingId* to = std::get_if<ThingId>(&give.where)) {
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
        if (const Thing* making = std::get_if<Thing>(&step)) {
            const bool may = making->owner != 0 ? holder(making->owner) : lies(making->place);
            made.push_back(making->id);
            return may;
        }
        return true;
    };
    return std::ranges::all_of(asked.steps, each);
}

// Does what a turn asked for.
void Things::done(Asked asked) {
    for (auto& step : asked.steps) {
        if (Carry* carry = std::get_if<Carry>(&step)) {
            if (carry->id == 0) {
                set_value(columns_[asked.column].carrying, carry->name, std::move(carry->value));
            } else if (Thing* found = thing(carry->id)) {
                set_value(found->carrying, carry->name, std::move(carry->value));
                changed_.insert(carry->id);
            }
        } else if (const Give* give = std::get_if<Give>(&step)) {
            // Destroyed already, by this same turn, is not given.
            if (thing(give->id) == nullptr) {
                continue;
            }
            Thing given = take(give->id);
            if (const world::Position* place = std::get_if<world::Position>(&give->where)) {
                given.owner = 0;
                given.place = world::normalized(*place);
            } else {
                given.owner = std::get<ThingId>(give->where);
                given.place = {};
                given.velocity = {};
            }
            put(std::move(given));
            changed_.insert(give->id);
        } else if (const Destroy* destroyed = std::get_if<Destroy>(&step)) {
            destroy(destroyed->id);
            changed_.insert(destroyed->id);
        } else if (Thing* made = std::get_if<Thing>(&step)) {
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

void Things::begin(std::vector<Seen> characters) {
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
            if (!kept.carrying.empty() || !kept.things.empty()) {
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

void Things::take_turns() {
    const auto partition = kinds_.find(kPartitionKind);
    for (const world::Sector column : awake_) {
        if (partition != kinds_.end()) {
            Taking turn(*this, column, 0, nullptr);
            partition->second->step(turn);
        }
        // Nothing joins or leaves the things while turns are taken.
        for (const Thing& each : columns_[column].things) {
            const auto kind = kinds_.find(each.kind);
            if (kind != kinds_.end()) {
                Taking turn(*this, column, each.id, &each.place);
                kind->second->step(turn);
            }
        }
    }
}

std::unique_ptr<Turn> Things::turn_of(ThingId character) {
    const Seen* seen = this->character(character);
    if (seen == nullptr) {
        return nullptr;
    }
    return std::make_unique<Taking>(*this, column_of(seen->place), character, &seen->place);
}

void Things::end() {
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
        if (thing(sent.to) != nullptr || character(sent.to) != nullptr) {
            due_.push_back(std::move(sent));
        }
    }
    hearing_.clear();
    partitions_hearing_.clear();
    going_.clear();
}

std::vector<std::pair<ThingId, world::Position>> Things::walking() const {
    std::vector<std::pair<ThingId, world::Position>> walking;
    for (const world::Sector column : awake_) {
        const auto found = columns_.find(column);
        if (found == columns_.end()) {
            continue;
        }
        for (const Thing& thing : found->second.things) {
            const Value* walks = value_of(thing.carrying, kWalks);
            if (const bool* truth = walks != nullptr ? std::get_if<bool>(walks) : nullptr;
                truth != nullptr && *truth) {
                walking.emplace_back(thing.id, thing.place);
            }
        }
    }
    std::ranges::sort(walking, {}, [](const auto& each) { return each.first; });
    return walking;
}

world::Vec3 Things::going(ThingId id) const {
    const auto found = going_.find(id);
    return found == going_.end() ? world::Vec3() : found->second;
}

void Things::moved(ThingId id, const world::Position& place, world::Vec3 velocity) {
    // One that has been given to be held has no body to follow.
    Thing* found = where_.contains(id) ? thing(id) : nullptr;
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
    Thing moving = take(id);
    moving.place = at;
    put(std::move(moving));
}

std::vector<Still> Things::stills_near(world::Sector column) const {
    std::vector<Still> stills;
    for (std::int32_t south = -1; south <= 1; ++south) {
        for (std::int32_t east = -1; east <= 1; ++east) {
            const auto found = columns_.find({column.x + east, 0, column.z + south});
            if (found == columns_.end()) {
                continue;
            }
            for (const Thing& thing : found->second.things) {
                const Value* box = value_of(thing.carrying, kBox);
                if (const auto* size = box != nullptr ? std::get_if<world::Vec3>(box) : nullptr) {
                    stills.push_back({.id = thing.id, .low = thing.place, .size = *size});
                }
            }
        }
    }
    std::ranges::sort(stills, {}, &Still::id);
    return stills;
}

namespace {

Seen seen_of(const Thing& thing) {
    return {
        .id = thing.id,
        .kind = thing.kind,
        .owner = thing.owner,
        .place = thing.place,
        .velocity = thing.velocity,
    };
}

} // namespace

std::vector<Seen> Things::all() const {
    std::vector<Seen> all;
    for (const auto& [column, kept] : columns_) {
        std::ranges::transform(kept.things, std::back_inserter(all), seen_of);
    }
    for (const auto& [holder, things] : held_) {
        std::ranges::transform(things, std::back_inserter(all), seen_of);
    }
    std::ranges::sort(all, {}, &Seen::id);
    return all;
}

std::vector<Seen> Things::held(ThingId by) const {
    std::vector<Seen> held;
    if (const auto found = held_.find(by); found != held_.end()) {
        std::ranges::transform(found->second, std::back_inserter(held), seen_of);
    }
    return held;
}

const Value* Things::carried(ThingId id, std::string_view name) const {
    const Thing* found = thing(id);
    return found != nullptr ? value_of(found->carrying, name) : nullptr;
}

ThingsKept Things::save() const {
    ThingsKept kept;
    for (const auto& [column, each] : columns_) {
        kept.things.insert(kept.things.end(), each.things.begin(), each.things.end());
        if (!each.carrying.empty() || !each.ids.ranges().empty()) {
            kept.columns.push_back(
                {.column = column, .carrying = each.carrying, .ids = each.ids.ranges()});
        }
    }
    for (const auto& [holder, things] : held_) {
        kept.things.insert(kept.things.end(), things.begin(), things.end());
    }
    std::ranges::sort(kept.things, {}, &Thing::id);
    kept.due = due_;
    kept.told = told_;
    kept.next_id = allocator_.next();
    kept.free_ids = allocator_.free();
    return kept;
}

void Things::restore(const ThingsKept& kept) {
    columns_.clear();
    where_.clear();
    held_.clear();
    holder_.clear();
    awake_.clear();
    for (const Thing& thing : kept.things) {
        put(thing);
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
