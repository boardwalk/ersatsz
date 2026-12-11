#pragma once

#include "render/scene.h"
#include "tumble/world.h"

// Turns the physics test scene into something to draw. It only reads the
// world and fills in a render::Scene, so it runs without a graphics device.
namespace client {

// The meshes the scene is drawn with, as the renderer named them.
struct TumbleMeshes {
    render::MeshId cube;    // from -1 to 1 on every axis
    render::MeshId sphere;  // radius 1
    render::MeshId capsule; // the character, at its real size
};

// A camera that circles a point, looking at it.
struct OrbitCamera {
    render::Vec3 target{0.0F, 1.0F, 0.0F};
    float yaw = 0.6F;   // radians around the vertical axis
    float pitch = 0.7F; // radians above the horizon
    float distance = 34.0F;

    [[nodiscard]] render::Camera camera() const;
};

render::Scene tumble_scene(const tumble::World& world, const TumbleMeshes& meshes,
                           const OrbitCamera& camera);

} // namespace client
