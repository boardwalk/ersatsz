#pragma once

namespace simcheck {

// Bodies that the physics engine moves must do the same on a machine that starts from a
// snapshot, also while they touch, sleep or cross between columns.
bool check_physics();

} // namespace simcheck
