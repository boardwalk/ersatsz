#pragma once

#include "client/bodies.h"
#include "client/client_settings.h"
#include "client/host_connection.h"
#include "client/looks.h"
#include "client/lying_objects.h"
#include "game/place_maker.h"
#include "interface/objects.h"
#include "render/renderer.h"
#include "sim/sim.h"
#include "view/level_view.h"
#include "world/level.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace client {

class Seat;

// Whatever moves faster than this has jumped there.
constexpr float kMaxSmoothSpeed = 120.0F; // metres a second

// State shared by a stage in the world and its seats.
struct StageState {
    render::Renderer& renderer;
    // Draws everything in exact step with the simulation, for checks.
    bool deterministic;
    bool bot;
    // Input is ignored, and players come from the recording.
    bool replayed;
    DebugView debug_view = DebugView::Off;
    std::unique_ptr<HostConnection> connection;
    // These two come from the host.
    world::Level level;
    std::shared_ptr<game::SharedPlaces> made_places;
    std::vector<world::Portal> portals;
    view::LevelMeshes level_meshes;
    std::shared_ptr<view::LandPool> land_pool;
    render::MeshId cube;
    render::MeshId sphere;
    render::MeshId shadow; // apart from the spheres of looks, to tell them apart
    Looks looks;
    Bodies bodies;
    LyingObjects lying_objects;
    std::vector<interface::StyledObject> styled_objects; // for this frame
    // Sorted by number, which is the order of the panes.
    std::vector<Seat*> seats;
    // The view bits in use, three per seat (render::Instance::views).
    std::uint32_t used_view_bits = 0;
    // Any character without a seat here: remote players and creatures.
    struct OtherCharacter {
        sim::ObjectId id; // of an object with a body
        sim::BodyView previous;
        sim::BodyView latest;
        // As drawn this frame and the last.
        sim::BodyView drawn;
        sim::BodyView previously_drawn;
    };
    std::vector<OtherCharacter> other_characters;
};

} // namespace client
