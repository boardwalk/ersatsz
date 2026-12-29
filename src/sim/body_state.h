#pragma once

#include "record/value.h"
#include "sim/state_hash.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Character/CharacterVirtual.h>

// The physics engine's state of a character's body. Jolt decides what is in
// it, both for saving and for hashing.
namespace sim {

[[nodiscard]] record::Bytes save_body(const JPH::CharacterVirtual& body);
// Returns false if the saved state is too short.
// `body` must be new. Returns false if the state is damaged.
[[nodiscard]] bool restore_body(JPH::CharacterVirtual& body, const record::Bytes& saved);
// Hashes the bytes that save_body() returns, without saving them.
void add_to_hash(StateHasher& hasher, const JPH::CharacterVirtual& body);

} // namespace sim
