#include "client/markers.h"

#include <cmath>
#include <numbers>

namespace client {

namespace {

constexpr render::Color kPortalExitColor{0.50F, 0.16F, 0.80F};
constexpr render::Color kSpawnerColor{0.85F, 0.08F, 0.06F};

// Half of each bar, in metres. The bars go into the ground, which may slope.
constexpr render::Vec3 kHalfBar(0.6F, 0.15F, 0.08F);
constexpr float kAboveGround = 0.05F;

} // namespace

std::vector<render::Instance> create_markers(const sim::Simulation& simulation,
                                             const std::deque<world::Portal>& portals,
                                             const world::Position& view, render::MeshId cube) {
    std::vector<render::Instance> instances;
    const auto add_cross = [&](const world::Position& at, render::Color color) {
        const world::Vec3 offset = world::get_offset(view, at);
        const render::Vec3 middle(offset.x, offset.y + kAboveGround - kHalfBar.y, offset.z);
        // Half of 45 degrees, to either side.
        const float cos = std::cos(std::numbers::pi_v<float> / 8.0F);
        const float sin = std::sin(std::numbers::pi_v<float> / 8.0F);
        for (const float side : {-sin, sin}) {
            instances.push_back({
                .mesh = cube,
                .transform = render::make_transform(middle, {0.0F, side, 0.0F, cos}, kHalfBar),
                .color = color,
            });
        }
    };
    for (const world::Portal& portal : portals) {
        add_cross(portal.to, kPortalExitColor);
    }
    for (const sim::ObjectInfo& object : simulation.get_objects()) {
        if (object.kind == "spawner") {
            add_cross(object.position, kSpawnerColor);
        }
    }
    return instances;
}

} // namespace client
