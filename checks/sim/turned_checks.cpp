#include "turned_checks.h"

#include "common/scripts.h"
#include "expect.h"
#include "sim/sim.h"

#include <cmath>
#include <memory>
#include <numbers>
#include <optional>
#include <utility>

namespace simcheck {

namespace {

constexpr sim::CharacterId kWho{1};
constexpr sim::ObjectId kGate = sim::IdAllocator::kFirstId + 5;
constexpr sim::ObjectId kProber = sim::IdAllocator::kFirstId + 6;
constexpr float kQuarter = std::numbers::pi_v<float> * 0.5F;

// Says which object a hit shape to the east touches, and which one a ball flying there hits.
class Prober final : public sim::Kind {
public:
    void step(sim::Turn& turn) const override {
        const sim::Body* body = turn.get_body();
        const sim::Solids* solids = turn.get_solids();
        if (body == nullptr || solids == nullptr) {
            return;
        }
        for (const sim::ObjectId hit : body->find_hits({
                 .from = {0.0F, 1.0F, 0.0F},
                 .to = {4.0F, 1.0F, 0.0F},
                 .radius = 0.1F,
             })) {
            turn.set_value("touched", hit);
        }
        const world::Position from = world::add_offset(body->get_position(), {0.0F, 1.0F, 0.0F});
        if (const std::optional<sim::PathHit> hit =
                solids->find_path_hit(from, {6.0F, 0.0F, 0.0F}, 0.1F, 0.1F, turn.get_self())) {
            turn.set_value("hit", hit->object);
        }
    }
    [[nodiscard]] bool can_have_body() const override {
        return true;
    }
    [[nodiscard]] sim::Answer<std::optional<sim::BodyDescription>>
    get_body(const sim::Values& /*values*/) const override {
        // Lies along the way it faces.
        return {
            .result =
                sim::BodyDescription{
                    .shape = sim::Capsule{.from = {}, .to = {1.0F, 0.0F, 0.0F}, .radius = 0.2F},
                    .motion = sim::Motion::Driven,
                },
            .read_values = {},
            .read_motion = {},
        };
    }
};

// A world with a gate whose corner is 3 m east of a character.
class Setup {
public:
    Setup(const std::vector<world::Piece>& floor, const world::Position& at, world::Vec3 size,
          world::Orientation orientation)
        : at_(at), simulation_(floor, {}, {}, make_kinds()) {
        simulation_.add_character(kWho, at);
        add(kGate, "gate", {3.0F, 0.0F, 0.0F}, {{"size", size}}, orientation);
        simulation_.step({});
        simulation_.step({});
    }

    void add(sim::ObjectId id, std::string kind, world::Vec3 offset, sim::Values values,
             world::Orientation orientation) {
        const world::Position position = world::normalize(world::add_offset(at_, offset));
        sim::Snapshot now = simulation_.save();
        now.objects.objects.push_back({
            .id = id,
            .kind = std::move(kind),
            .owner = {},
            .position = position,
            .values = std::move(values),
            .velocity = {},
            .orientation = orientation,
            .angular_velocity = {},
        });
        restored_ = simulation_.restore(now) && restored_;
    }

    // Returns how far a thin ball gets to the east, from this height and this far south.
    [[nodiscard]] float measure(float height, float south) const {
        return simulation_.measure_clear_distance(kWho,
                                                  world::add_offset(at_, {0.0F, height, south}),
                                                  {8.0F, 0.0F, 0.0F}, kRadius) +
               kRadius;
    }

    [[nodiscard]] sim::Simulation& get_simulation() {
        return simulation_;
    }
    [[nodiscard]] bool is_restored() const {
        return restored_;
    }

private:
    static constexpr float kRadius = 0.01F;

    static sim::Kinds make_kinds() {
        sim::Kinds kinds = check::load_kinds();
        kinds.by_name.emplace("prober", std::make_unique<Prober>());
        return kinds;
    }

    world::Position at_;
    sim::Simulation simulation_;
    bool restored_ = true;
};

bool is_near(float value, float wanted) {
    return std::abs(value - wanted) < 0.05F;
}

} // namespace

bool check_turned_bodies(const std::vector<world::Piece>& floor, const world::Position& at) {
    Expect expect;
    const Setup straight(floor, at, {2.0F, 2.0F, 2.0F}, {});
    expect(is_near(straight.measure(1.0F, 1.0F), 3.0F) && straight.measure(1.0F, -1.0F) > 7.0F,
           "a box that is not turned is somewhere else");

    // Its corner points west, so the faces go back on both sides.
    Setup turned(floor, at, {2.0F, 2.0F, 2.0F}, world::make_orientation(kQuarter / 2.0F, 0, 0));
    expect(is_near(turned.measure(1.0F, 1.0F), 4.0F) && is_near(turned.measure(1.0F, -1.0F), 4.0F),
           "a box does not turn with its object");

    // Its long side points up, and its top to the west.
    const Setup raised(floor, at, {4.0F, 1.0F, 2.0F}, world::make_orientation(0, kQuarter, 0));
    expect(is_near(raised.measure(3.5F, 1.0F), 2.0F) && raised.measure(4.5F, 1.0F) > 7.0F,
           "a box does not lean over with its object");

    turned.add(kProber, "prober", {0.0F, 0.0F, -1.0F}, {}, world::make_orientation(kQuarter, 0, 0));
    sim::Simulation& simulation = turned.get_simulation();
    simulation.step({});
    simulation.step({});
    simulation.step({});
    const sim::Value* touched = simulation.get_objects().get_value(kProber, "touched");
    const sim::Value* hit = simulation.get_objects().get_value(kProber, "hit");
    expect(turned.is_restored() && touched != nullptr && *touched == sim::Value(kGate) &&
               hit != nullptr && *hit == sim::Value(kGate),
           "an attack does not find a turned box");
    const sim::Capsule lying = simulation.get_body(kProber).shape;
    expect(is_near(lying.to.x, 0.0F) && is_near(lying.to.z, -1.0F),
           "a capsule does not turn with its object");
    return expect.is_good();
}

} // namespace simcheck
