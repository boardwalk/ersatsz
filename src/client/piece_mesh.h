#pragma once

#include "render/scene.h"
#include "world/pieces.h"
#include "world/position.h"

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

} // namespace client
