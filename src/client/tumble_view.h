#pragma once

#include "client/camera.h"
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

render::Scene tumble_scene(const tumble::World& world, const TumbleMeshes& meshes,
                           const OrbitCamera& camera);

} // namespace client
