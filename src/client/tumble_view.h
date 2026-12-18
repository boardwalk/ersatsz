#pragma once

#include "client/camera.h"
#include "render/scene.h"
#include "tumble/world.h"

#include <vector>

// Turns the physics test scene into something to draw. It only reads the
// world and fills in a render::Scene, so it runs without a graphics device.
namespace client {

// The meshes the scene is drawn with, as the renderer named them.
struct TumbleMeshes {
    render::MeshId cube;    // from -1 to 1 on every axis
    render::MeshId sphere;  // radius 1
    render::MeshId capsule; // the character, at its real size
};

// The scene, each thing drawn the frame before where `before` has it, if it
// has as many things as are drawn now, in the same order.
render::Scene tumble_scene(const tumble::World& world, const TumbleMeshes& meshes,
                           const OrbitCamera& camera, const std::vector<render::Mat4>& before);

} // namespace client
