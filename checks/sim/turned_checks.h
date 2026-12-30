#pragma once

#include "world/pieces.h"
#include "world/position.h"

#include <vector>

namespace simcheck {

// Bodies must collide where their objects' orientations turn them, also when those lean over.
bool check_turned_bodies(const std::vector<world::Piece>& floor, const world::Position& at);

} // namespace simcheck
