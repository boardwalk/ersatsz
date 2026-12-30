#pragma once

#include "sim/objects.h"

#include <cmath>
#include <cstddef>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The turn of one object or partition. Only objects.cpp uses this.
// docs/simulation.md explains turns.
namespace sim {

[[nodiscard]] inline float get_length(world::Vec3 metres) {
    return std::sqrt((metres.x * metres.x) + (metres.y * metres.y) + (metres.z * metres.z));
}

// `self` is null in a partition's turn, and stays where it is until the turns are over.
// Threads take the turns of different columns at once, so a turn changes nothing shared.
class Objects::ObjectTurn final : public Turn {
public:
    // `turns` gets what the turn asks for. `user_column` is set for the turn of an
    // object that another one uses: the column whose turns are being taken.
    ObjectTurn(Objects& objects, std::vector<TurnRequests>& turns, world::Sector column,
               const Object* self, const world::Position* place,
               std::optional<world::Sector> user_column = std::nullopt)
        : objects_(objects), turns_(turns), column_(column),
          ids_column_(user_column.value_or(column)), is_used_(user_column.has_value()),
          self_object_(self), self_(self != nullptr ? self->id : ObjectId()), place_(place),
          asked_(turns.size()) {
        turns_.push_back({.column = column, .is_used = is_used_, .requests = {}});
    }

    [[nodiscard]] ObjectId get_self() const override {
        return self_;
    }
    [[nodiscard]] double get_world_time() const override {
        return objects_.clock_.get_time(objects_.tick_);
    }
    [[nodiscard]] double get_seconds() const override {
        return objects_.clock_.tick_rate.get_seconds();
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
            .orientation = id == self_ ? find_own_orientation() : object->orientation,
            .angular_velocity =
                body != nullptr ? body->get_angular_velocity() : object->angular_velocity,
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
        if (!id) {
            const auto column = objects_.columns_.find(column_);
            return !self_ && column != objects_.columns_.end()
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
        // Only its own column and those beside it, however many others are awake.
        for (const world::Sector column : world::get_columns_around(column_)) {
            const auto found = objects_.columns_.find(column);
            if (found == objects_.columns_.end() || !objects_.is_awake(column)) {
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
        if (!self_) {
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
    [[nodiscard]] const Solids* get_solids() const override {
        return objects_.bodies_ != nullptr && !is_used_
                   ? objects_.bodies_->find_solids(self_, column_)
                   : nullptr;
    }

    [[nodiscard]] std::optional<float> get_use_reach(ObjectId id) const override {
        const Object* object = find_visible(id);
        const Kind* kind = object != nullptr ? objects_.find_kind(*object) : nullptr;
        return kind != nullptr ? objects_.kinds_->use_reaches.ask(id, *kind, object->values)
                               : std::nullopt;
    }

    void use(ObjectId id, ObjectId with) override {
        const Object* used = find_visible(id);
        const Kind* kind = used != nullptr ? objects_.find_kind(*used) : nullptr;
        if (kind == nullptr) {
            return;
        }
        const world::Position* place = objects_.find_position(*used);
        ObjectTurn turn(objects_, turns_, get_column(*place), used, place, ids_column_);
        kind->use(turn, self_, with);
    }

    void set_value(std::string_view name, Value value) override {
        get_changes().emplace_back(
            SetValue{.id = self_, .name = std::string(name), .value = std::move(value)});
    }

    void set_orientation(world::Orientation orientation) override {
        // An object that stays as it is changes nothing.
        if (orientation != find_own_orientation()) {
            get_changes().emplace_back(SetOrientation{.id = self_, .orientation = orientation});
        }
    }

    void give(ObjectId id, const Destination& destination) override {
        get_changes().emplace_back(Give{.id = id, .destination = destination});
    }

    [[nodiscard]] bool has_kind(std::string_view kind) const override {
        return objects_.kinds_->by_name.contains(kind);
    }

    [[nodiscard]] bool can_put_inside(ObjectId id, ObjectId holder) const override {
        return objects_.can_put_inside(get_changes(), id, holder);
    }

    ObjectId make(std::string_view kind, const Destination& destination, Values values,
                  world::Orientation orientation, world::Vec3 velocity) override {
        if (!has_kind(kind)) {
            return {};
        }
        // Another thread may be taking the turns of a used object's own column, so
        // its ids come from the user's.
        const ObjectId id = objects_.columns_.find(ids_column_)->second.ids.take();
        if (id) {
            const world::Position* place = std::get_if<world::Position>(&destination);
            get_changes().emplace_back(Object{
                .id = id,
                .kind = std::string(kind),
                .owner = place != nullptr ? ObjectId() : std::get<ObjectId>(destination),
                .position = place != nullptr ? world::normalize(*place) : world::Position(),
                .values = std::move(values),
                .velocity = place != nullptr ? velocity : world::Vec3(),
                .orientation = place != nullptr ? orientation : world::Orientation(),
                .angular_velocity = {},
            });
        }
        return id;
    }

    void push(ObjectId id, world::Vec3 impulse, const std::optional<world::Position>& at) override {
        get_changes().emplace_back(Push{.id = id, .impulse = impulse, .at = at});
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

private:
    // The turn's own body, or null if it has none. A used object gets none: its body
    // may be in a partition that another thread is working in.
    [[nodiscard]] Body* find_body() const {
        return objects_.bodies_ != nullptr && self_ && !is_used_
                   ? objects_.bodies_->find_body(self_)
                   : nullptr;
    }

    // The last one that this turn has set comes first.
    [[nodiscard]] world::Orientation find_own_orientation() const {
        for (const auto& step : get_changes() | std::views::reverse) {
            if (const auto* set = std::get_if<SetOrientation>(&step)) {
                return set->orientation;
            }
        }
        return self_object_ != nullptr ? self_object_->orientation : world::Orientation();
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
        return turns_[asked_].requests;
    }
    [[nodiscard]] const Requests& get_changes() const {
        return turns_[asked_].requests;
    }

    Objects& objects_;
    // Of the column whose turns are being taken.
    std::vector<TurnRequests>& turns_;
    world::Sector column_;
    // New objects get their ids from this column.
    world::Sector ids_column_;
    bool is_used_;
    const Object* self_object_;
    ObjectId self_;
    const world::Position* place_;
    std::size_t asked_;
};

} // namespace sim
