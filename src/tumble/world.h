#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

// A small physics scene to test and look at: a room of static blocks, loose
// boxes and balls, and a character that walks and jumps among them. Bodies are
// created and destroyed while it runs. src/physicscheck proves that it
// replays, rewinds and reloads exactly; the client draws it.
//
// How state is saved here is how the simulation will have to do it. Jolt's
// SaveState covers only what its step changes; it does not record which bodies
// exist. So we give every body its ID ourselves, keep a record from which the
// body can be created again, and a snapshot is those records plus Jolt's data.
//
// Nothing here names a Jolt type, so code that uses the scene does not need
// Jolt's headers.
namespace tumble {

constexpr float kTickSeconds = 1.0F / 60.0F;

// The character is a capsule this size, standing on its end.
constexpr float kCharacterRadius = 0.4F;
constexpr float kCharacterHalfHeight = 0.5F; // of the straight part

enum class Kind : std::uint8_t { Block, LooseBox, LooseBall };

// What our own state holds about a body: enough to create it again.
struct BodyRecord {
    Kind kind = Kind::Block;
    float size = 0.0F; // half the side of a box, or the radius of a ball
    float x = 0.0F;    // where it was created
    float y = 0.0F;
    float z = 0.0F;
};

struct Snapshot {
    std::map<std::uint32_t, BodyRecord> bodies;
    std::uint32_t next_id = 0;
    std::uint64_t random = 0;
    std::string jolt; // SaveState of the physics system, then of the character
};

// Where a body is now, for drawing.
struct BodyView {
    Kind kind = Kind::Block;
    float size = 0.0F;
    std::array<float, 3> position{};
    std::array<float, 4> rotation{}; // a quaternion: x, y, z, w
};

// Sets Jolt up for the process. Keep one alive around every World.
class Runtime {
public:
    Runtime();
    ~Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;
};

class World {
public:
    // Steps on this many threads; the results do not depend on how many.
    explicit World(int threads);
    ~World();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    // Fills an empty world with the scene.
    void build();

    // One tick. Everything it does follows from the state and the tick number.
    void step(std::uint32_t tick);

    [[nodiscard]] Snapshot save() const;

    // Makes this world equal to the snapshot, whatever it holds now. False if
    // Jolt refuses the snapshot.
    [[nodiscard]] bool restore(const Snapshot& snapshot);

    // A hash of everything a snapshot holds.
    [[nodiscard]] std::uint64_t hash() const;

    [[nodiscard]] std::vector<BodyView> bodies() const;

    // The middle of the character's capsule.
    [[nodiscard]] std::array<float, 3> character_position() const;

private:
    class Scene;
    std::unique_ptr<Scene> scene_;
};

} // namespace tumble
