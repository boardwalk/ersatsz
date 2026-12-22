#pragma once

#include "render/scene.h"
#include "world/pieces.h"
#include "world/position.h"

#include <cstddef>
#include <vector>

namespace view {

// What pieces look like: one mesh holding every piece, each as a closed shape
// of its own, measured from `origin`. Pieces that touch are not joined up, and
// the faces between them are left in: nothing that draws this needs them
// gone. A piece's shape is the one it collides as.
//
// Each face is whole: two triangles for a square side. The tops of boxes and
// ramps are checkered, the shader drawing a checkerboard of metre squares
// that lies the same way all over the world, whatever is under it, to read
// distances off.
[[nodiscard]] render::MeshData pieces_mesh(const std::vector<world::Piece>& pieces,
                                           world::Cell origin);

// What the meshes of the world are put together with, for whatever else
// makes one.

// A flat face with these corners in order round its edge, either way round,
// seen from the side that `out` points to.
void add_mesh_face(render::MeshData& mesh, std::vector<render::Vec3> corners, render::Vec3 out,
                   render::Color color);

// The colour of ground seen from above, in one of the two shades of the
// checkerboard, and of the sides of things.
[[nodiscard]] render::Color ground_color(world::Surface surface, bool light);
[[nodiscard]] render::Color wall_color(world::Surface surface);

// Gives each of these vertices of a mesh the one way up that all of them at
// the same place share between them, so that light falls on what they make
// as on one surface.
void smooth_normals(render::MeshData& mesh, const std::vector<std::size_t>& vertices);

} // namespace view
