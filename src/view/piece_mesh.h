#pragma once

#include "render/scene.h"
#include "world/pieces.h"
#include "world/position.h"

#include <cstddef>
#include <vector>

namespace view {

// Makes one mesh for each piece, in the same shape that it collides as. Higher
// tops are lighter.
[[nodiscard]] std::vector<render::MeshData>
make_piece_meshes(const std::vector<world::Piece>& pieces, world::Cell origin);

// The corners go around the edge in either direction. `out` points away from
// the front.
void add_mesh_face(render::MeshData& mesh, std::vector<render::Vec3> corners, render::Vec3 out,
                   render::Color color);

// The ground has a checkerboard, to help judge distances. `is_light` picks the
// shade.
[[nodiscard]] render::Color get_ground_color(world::Surface surface, bool light);
[[nodiscard]] render::Color get_wall_color(world::Surface surface);

// Gives vertices in the same place the same normal.
void smooth_normals(render::MeshData& mesh, const std::vector<std::size_t>& vertices);

} // namespace view
