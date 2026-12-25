#include "look_checks.h"

#include "expect.h"
#include "game/object_messages.h"
#include "sim/answers.h"
#include "sim/object.h"

#include <optional>
#include <string_view>
#include <variant>

namespace simcheck {

namespace {

// Counts how often it is asked, and can be used from as far as its value `far`.
class Counter final : public sim::Kind {
public:
    void step(sim::Turn& /*turn*/) const override {}
    [[nodiscard]] sim::Answer<std::optional<float>>
    get_use_reach(const sim::Values& values) const override {
        times_ += 1;
        const sim::Value* far = sim::find_value(values, "far");
        const sim::Value read = far != nullptr ? *far : sim::Value();
        const double* metres = std::get_if<double>(&read);
        return {
            .result = metres != nullptr ? std::optional(static_cast<float>(*metres)) : std::nullopt,
            .read_values = {{"far", read}},
        };
    }
    [[nodiscard]] int get_times() const {
        return times_;
    }

private:
    mutable int times_ = 0;
};

void check_answers(Expect& expect) {
    const Counter kind;
    const Counter other;
    sim::Answers<std::optional<float>> reaches(&sim::Kind::get_use_reach);
    expect(reaches.ask(7, kind, {{"far", 2.0}}) == 2.0F &&
               reaches.ask(7, kind, {{"far", 2.0}, {"health", 1.0}}) == 2.0F &&
               kind.get_times() == 1,
           "a kind is asked again when a value that it did not read changes");
    expect(reaches.ask(7, kind, {{"far", 3.0}}) == 3.0F && !reaches.ask(7, kind, {}) &&
               kind.get_times() == 3,
           "a kind is not asked again when a value that it read changes");
    static_cast<void>(reaches.ask(7, other, {}));
    expect(other.get_times() == 1, "an object of another kind gets the answer of an old one");
    reaches.forget_unasked();
    expect(reaches.find(7) != nullptr, "an answer is forgotten too soon");
    reaches.forget_unasked();
    expect(reaches.find(7) == nullptr, "an answer is never forgotten");
}

} // namespace

bool check_looks() {
    Expect expect;
    const sim::Kinds kinds = game::load_kinds();
    const auto ask = [&](std::string_view kind, const sim::Values& values = {}) {
        return kinds.find(kind)->second->get_look(values);
    };
    const auto get_look = [&](std::string_view kind, const sim::Values& values = {}) {
        return ask(kind, values).result;
    };
    const world::Vec3 box(0.5F, 3.0F, 2.0F);
    const std::optional<sim::Look> door = get_look("door", {{"box", box}, {"lock", 1.0}});
    const std::optional<sim::Look> key = get_look("key", {{"lock", 1.0}});
    const std::optional<sim::Look> other_key = get_look("key", {{"lock", 2.0}});
    expect(door && door->parts.size() == 1 && door->parts.front().size == box &&
               door->parts.front().middle == box * 0.5F,
           "a door does not look as large as it is");
    expect(door && key && other_key && key->parts.front().color == door->parts.front().color &&
               key->parts.front().color != other_key->parts.front().color,
           "a key does not have the colour of its own door only");
    const std::optional<sim::Look> character = get_look("character");
    const std::optional<sim::Look> baddie = get_look("baddie");
    expect(character && baddie && character->parts.size() == 2 && character->parts != baddie->parts,
           "a baddie does not look different from a character");
    // A script is asked again only if a value that it read has changed.
    const sim::Values read = ask("door", {{"box", box}, {"lock", 1.0}}).read_values;
    expect(sim::is_current(read, {{"box", box}, {"lock", 1.0}, {"site", 3.0}}) &&
               !sim::is_current(read, {{"box", box}, {"lock", 2.0}}) &&
               !sim::is_current(read, {{"box", box}}),
           "a door's look does not depend on just its box and its lock");
    expect(sim::is_current(ask("baddie").read_values, {{"melee_attack", 12.0}}),
           "a baddie's look depends on values that it does not use");
    const std::optional<sim::Look> hurt = get_look("baddie", {{"health", 10.0}});
    const std::optional<sim::Look> dead = get_look("baddie", {{"health", 0.0}});
    expect(baddie && hurt && dead && hurt->parts == baddie->parts && dead->parts != baddie->parts,
           "a dead baddie does not look different from a living one");
    const std::optional<sim::Look> full = get_look("chest", {{"box", box}});
    const std::optional<sim::Look> empty = get_look("chest", {{"box", box}, {"full_at", 9.0}});
    expect(full && empty && full->parts != empty->parts,
           "an empty chest does not look different from a full one");
    expect(!get_look("spawner"), "a spawner has a look, so no marker shows it");
    check_answers(expect);
    return expect.is_good();
}

} // namespace simcheck
