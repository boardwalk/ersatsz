#pragma once

#include "render/math.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// What to draw, as plain data. The renderer's whole input is a Scene, and a
// Scene knows nothing about the graphics API, so the code that decides what is
// on screen can be written and tested without one.
namespace render {

// Linear, not gamma-encoded.
struct Color {
    float r = 1.0F;
    float g = 1.0F;
    float b = 1.0F;

    constexpr Color() = default;
    constexpr Color(float r_, float g_, float b_) : r(r_), g(g_), b(b_) {}
};

// A mesh's own colours, one for each corner, are multiplied by the colour of
// the instance that draws it. White leaves the instance's colour as it is.
struct Vertex {
    Vec3 position;
    Vec3 normal;
    Color color;
};

// Triangles, three indices each, counter-clockwise seen from outside.
struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
};

// Names a mesh that Renderer::add_mesh has taken.
struct MeshId {
    std::uint32_t value = 0;
};

// One mesh drawn once. A face seen from behind is not drawn.
struct Instance {
    MeshId mesh;
    Mat4 transform;
    Color color;
};

// A box with its sides square to the axes.
struct Box {
    Vec3 low;
    Vec3 high;
};

// The most boxes a cut's place can be made of; any more are ignored.
constexpr std::size_t kMaxCutBoxes = 16;

// A cut into a view: a place to look into, whatever is in the way.
//
// Along every line of sight, whatever comes before the line first enters the
// place is left out, and from there on everything is drawn as usual: the
// scene's background shows where the line comes to nothing after that. Where
// a line enters the place inside something solid, the solid thing is shown
// cut through, in one flat colour, as in a drawing of a building with a wall
// taken off. A line that never enters the place shows that colour too.
//
// The camera must be outside the place: from inside it there is nothing to
// cut.
struct Cut {
    // The boxes that between them make up the place. They may touch or
    // overlap.
    std::vector<Box> into;
    // The colour of a solid thing where the cut goes through it, and of
    // everything along a line of sight that never enters the place.
    Color face;
};

// One picture of a world.
struct View {
    // Solid things. Each mesh must be closed, with no holes in its skin, for
    // a cut to tell where it goes through one; they may touch and overlap
    // one another freely.
    std::vector<Instance> solids;
    // Anything else: a mesh that is not closed, or that should not show a cut
    // face. A cut takes away what is in front of it all the same.
    std::vector<Instance> others;
    // Things that no cut takes anything away from.
    std::vector<Instance> whole;
    // The surface of the ground: sheets with the ground on one side of them
    // and air on the other, seen only from the air's side. A cut takes away
    // what is in front of it, as it does of anything.
    std::vector<Instance> ground;
    // The ground that those are the surface of, as closed shapes. Never
    // drawn: only there for a cut to tell when it goes through the ground.
    std::vector<Instance> buried;
    // With no cut, a view is all of the above as any renderer would draw it.
    std::optional<Cut> cut;
    // Set when the camera is in the ground, and there is no cut: the colour
    // of the ground's inside. A line of sight shows the world only from
    // where it comes out through the ground's surface into the air, and one
    // that never does shows this.
    std::optional<Color> inside;
};

// How far apart the peaks are in a picture coloured by position.
constexpr float kPositionWave = 8.0F;

struct Camera {
    Vec3 position{0.0F, 0.0F, 10.0F};
    Vec3 target;
    float fov_y_radians = 0.8F;
    float near = 0.1F;
    // A hundred kilometres.
    float far = 100'000.0F;
};

struct Scene {
    Camera camera;
    // What shows where a line of sight comes to nothing: the sky.
    Color background{0.02F, 0.025F, 0.035F};
    // The world is drawn curving down and away from the camera, as the
    // ground of a planet with this radius does, in the scene's units; flat
    // if it is nothing. The curve starts this far from the camera, so that
    // what is near is drawn just where it is.
    float curve_radius = 0.0F;
    float curve_from = 500.0F;
    // Things fade into the background with distance: all but a third of
    // their own colour is gone this far off. Not at all if it is nothing.
    float haze = 0.0F;
    // The way the light travels, from one sun infinitely far away.
    Vec3 light_direction{-0.4F, -1.0F, -0.3F};
    View view;
    // For checking pictures: colours every surface by where it is and by
    // nothing else. Each of red, green and blue goes from 0 to 1 and back
    // along one axis of the scene, every `kPositionWave` units.
    bool positions = false;
};

} // namespace render
