// The part of the objects that checks and applies what a turn asked for.

#include "sim/objects.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace sim {

bool Objects::can_put_inside(std::span<const Request> earlier, ObjectId id, ObjectId holder) const {
    // The last request about an object counts.
    const auto find_change = [&](ObjectId of) {
        return std::ranges::find_if(earlier | std::views::reverse, [&](const Request& each) {
            const auto* given = std::get_if<Give>(&each);
            const auto* destroyed = std::get_if<Destroy>(&each);
            const auto* made = std::get_if<Object>(&each);
            return (given != nullptr && given->id == of) ||
                   (destroyed != nullptr && destroyed->id == of) ||
                   (made != nullptr && made->id == of);
        });
    };
    while (holder) {
        if (holder == id) {
            return false;
        }
        if (const auto change = find_change(holder); change != earlier.rend()) {
            if (std::holds_alternative<Destroy>(*change)) {
                return false;
            }
            if (const auto* made = std::get_if<Object>(&*change)) {
                holder = made->owner;
            } else {
                const auto* to = std::get_if<ObjectId>(&std::get<Give>(*change).destination);
                holder = to != nullptr ? *to : ObjectId();
            }
        } else {
            const Object* object = find_object(holder);
            holder = object != nullptr ? object->owner : ObjectId();
        }
    }
    return true;
}

// A turn may only change objects near it that no earlier turn has changed.
struct Objects::RequestChecker {
    const Objects& objects;
    world::Sector column;
    std::span<const Request> earlier;
    // Objects that the turn makes can hold ones that it makes later.
    std::vector<ObjectId> created;

    bool operator()(const SetValue& set) const {
        return !set.id || can_change(set.id);
    }
    bool operator()(const SetOrientation& set) const {
        return can_change(set.id);
    }
    bool operator()(const Give& give) const {
        if (!can_move(give.id)) {
            return false;
        }
        if (const ObjectId* to = std::get_if<ObjectId>(&give.destination)) {
            return can_hold(*to) && objects.can_put_inside(earlier, give.id, *to);
        }
        return is_near(std::get<world::Position>(give.destination));
    }
    bool operator()(const Destroy& destroyed) const {
        return can_move(destroyed.id);
    }
    bool operator()(const Object& object) {
        const bool allowed =
            object.owner
                ? can_hold(object.owner) && objects.can_put_inside(earlier, object.id, object.owner)
                : is_near(object.position);
        created.push_back(object.id);
        return allowed;
    }
    // Always allowed, because a character pushes what it stands on in every turn. If that is
    // gone, it must not cost it the turn.
    bool operator()(const Push& /*push*/) const {
        return true;
    }
    bool operator()(const ObjectMessage& /*message*/) const {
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
        return world::is_same_or_beside(column, get_column(world::normalize(position)));
    }
};

bool Objects::can_apply(const TurnRequests& turn) const {
    RequestChecker checker{
        .objects = *this,
        .column = turn.column,
        .earlier = {},
        .created = {},
    };
    const std::span<const Request> requests = turn.requests;
    for (std::size_t index = 0; index < requests.size(); ++index) {
        checker.earlier = requests.first(index);
        if (!std::visit(checker, requests[index])) {
            return false;
        }
    }
    return true;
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
        object.orientation = {};
        object.angular_velocity = {};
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
    void operator()(const SetOrientation& set) const {
        if (Object* found = objects.find_object(set.id)) {
            found->orientation = set.orientation;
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
    // One that is too far away may be unknown to a client that has this turn.
    void operator()(const Push& push) const {
        if (objects.is_present(push.id) && objects.is_within_reach(column, push.id)) {
            objects.pushes_.push_back(push);
        }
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
};

void Objects::apply(TurnRequests turn) {
    const RequestApplier applier{.objects = *this, .column = turn.column};
    for (auto& step : turn.requests) {
        std::visit(applier, step);
    }
}

} // namespace sim
