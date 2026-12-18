#include "client/tumble_view.h"

#include <cmath>
#include <cstddef>

namespace client {

namespace {

constexpr render::Color kFloorLight{0.30F, 0.32F, 0.36F};
constexpr render::Color kFloorDark{0.23F, 0.25F, 0.29F};
constexpr render::Color kWall{0.46F, 0.40F, 0.33F};
constexpr render::Color kLooseBox{0.85F, 0.36F, 0.08F};
constexpr render::Color kLooseBall{0.10F, 0.40F, 0.85F};
constexpr render::Color kCharacter{0.22F, 0.72F, 0.30F};

render::Color color_of(const tumble::BodyView& body) {
    switch (body.kind) {
    case tumble::Kind::LooseBox:
        return kLooseBox;
    case tumble::Kind::LooseBall:
        return kLooseBall;
    case tumble::Kind::Block:
        break;
    }
    if (body.position[1] > 0.0F) {
        return kWall;
    }
    // The floor is a checkerboard, so that distances can be read off it.
    const auto column = static_cast<int>(std::floor(body.position[0]));
    const auto row = static_cast<int>(std::floor(body.position[2]));
    return (column + row) % 2 == 0 ? kFloorLight : kFloorDark;
}

} // namespace

render::Scene tumble_scene(const tumble::World& world, const TumbleMeshes& meshes,
                           const OrbitCamera& camera, const std::vector<render::Mat4>& before) {
    render::Scene scene;
    scene.camera = camera.camera();
    std::vector<render::Instance>& instances = scene.view.solids;
    for (const tumble::BodyView& body : world.bodies()) {
        const render::Vec3 position(body.position[0], body.position[1], body.position[2]);
        const render::Quat rotation(body.rotation[0], body.rotation[1], body.rotation[2],
                                    body.rotation[3]);
        instances.push_back({
            .mesh = body.kind == tumble::Kind::LooseBall ? meshes.sphere : meshes.cube,
            .transform = render::transform(position, rotation, {body.size, body.size, body.size}),
            .color = color_of(body),
            .far_form = {},
        });
    }
    const auto character = world.character_position();
    instances.push_back({
        .mesh = meshes.capsule,
        .transform =
            render::transform({character[0], character[1], character[2]}, {}, {1.0F, 1.0F, 1.0F}),
        .color = kCharacter,
        .far_form = {},
    });
    if (before.size() == instances.size()) {
        for (std::size_t i = 0; i < instances.size(); ++i) {
            instances[i].before = before[i];
        }
    }
    return scene;
}

} // namespace client
