#pragma once

#include "render/scene.h"
#include "world/pieces.h"
#include "world/position.h"

#include <cstddef>
#include <vector>

namespace client {

// The colour of what is not shown: what a place under a roof is seen
// against, and the face of something solid where a view is cut through it.
constexpr render::Color kDark{0.022F, 0.02F, 0.024F};

// What pieces look like: one mesh holding every piece, each as a closed shape
// of its own, measured from `origin`. Pieces that touch are not joined up, and
// the faces between them are left in: nothing that draws this needs them
// gone. A piece's shape is the one it collides as.
//
// Every face is divided along the same lines, so that the faces of one piece
// meet corner to corner, with no gap for anything to show through, and so do
// the faces of pieces that lie side by side.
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

} // namespace client
