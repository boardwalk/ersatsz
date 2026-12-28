#include "answer_checks.h"

#include "common/scripts.h"
#include "expect.h"
#include "game/object_messages.h"
#include "sim/answers.h"
#include "sim/object.h"

#include <optional>
#include <variant>
#include <vector>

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
            .read_motion = {},
        };
    }
    [[nodiscard]] sim::Answer<std::vector<sim::Animation>>
    get_animations(const sim::Values& /*values*/, const sim::Values& motion) const override {
        times_ += 1;
        const sim::Value* speed = sim::find_value(motion, "speed");
        return {
            .result = {},
            .read_values = {},
            .read_motion = {{"speed", speed != nullptr ? *speed : sim::Value()}},
        };
    }
    [[nodiscard]] int get_times() const {
        return times_;
    }

private:
    mutable int times_ = 0;
};

} // namespace

bool check_answers() {
    Expect expect;
    const Counter kind;
    const Counter other;
    sim::Answers<std::optional<float>> reaches(&sim::Kind::get_use_reach);
    expect(reaches.ask({7}, kind, {{"far", 2.0}}) == 2.0F &&
               reaches.ask({7}, kind, {{"far", 2.0}, {"health", 1.0}}) == 2.0F &&
               kind.get_times() == 1,
           "a kind is asked again when a value that it did not read changes");
    expect(reaches.ask({7}, kind, {{"far", 3.0}}) == 3.0F && !reaches.ask({7}, kind, {}) &&
               kind.get_times() == 3,
           "a kind is not asked again when a value that it read changes");
    static_cast<void>(reaches.ask({7}, other, {}));
    expect(other.get_times() == 1, "an object of another kind gets the answer of an old one");
    reaches.forget_unasked();
    expect(reaches.find({7}) != nullptr, "an answer is forgotten too soon");
    reaches.forget_unasked();
    expect(reaches.find({7}) == nullptr, "an answer is never forgotten");
    const Counter mover;
    sim::Answers<std::vector<sim::Animation>, sim::Values> animations(&sim::Kind::get_animations);
    static_cast<void>(animations.ask({7}, mover, {}, {{"rise", 0.0}, {"speed", 1.0}}));
    static_cast<void>(animations.ask({7}, mover, {}, {{"rise", 5.0}, {"speed", 1.0}}));
    expect(mover.get_times() == 1,
           "a kind is asked again when a motion that it did not read changes");
    static_cast<void>(animations.ask({7}, mover, {}, {{"rise", 5.0}, {"speed", 2.0}}));
    expect(mover.get_times() == 2, "a kind is not asked again when a motion that it read changes");
    // A script tells which values it read by reading them.
    const sim::Kinds kinds = check::load_kinds();
    const world::Vec3 box(1.0F, 3.0F, 2.0F);
    const sim::Answer<std::optional<sim::Look>> gate =
        kinds.by_name.find("gate")->second->get_look({{"box", box}, {"other", 1.0}});
    expect(gate.result && gate.result->parts.front().size == box &&
               sim::is_current(gate.read_values, {{"box", box}, {"other", 2.0}}) &&
               !sim::is_current(gate.read_values, {{"box", box * 2.0F}}),
           "the look of an object does not depend on just what its script read");
    return expect.is_good();
}

} // namespace simcheck
