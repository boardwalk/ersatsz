#pragma once

#include "client/client_settings.h"
#include "client/host_connection.h"
#include "render/renderer.h"
#include "sim/sim.h"
#include "view/level_view.h"
#include "world/level.h"

#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

namespace client {

class Seat;

inline constexpr render::Color kCharacterColor{0.22F, 0.72F, 0.30F};

// State shared by a stage in the world and its seats.
struct StageState {
    render::Renderer& renderer;
    // Draws everything in exact step with the simulation, for checks.
    bool deterministic;
    bool bot;
    // Input is ignored, and players come from the recording.
    bool replayed;
    DebugView debug_view = DebugView::Off;
    // Declared first so it is destroyed last: other threads may still be
    // building land from the host's map.
    std::unique_ptr<HostConnection> connection;
    world::Level level;
    std::deque<world::Portal> portals;
    // Drawn by every seat.
    view::LevelMeshes level_meshes;
    std::shared_ptr<view::LandPool> land_pool;
    render::MeshId capsule;
    render::MeshId cube;
    render::MeshId sphere;
    // Sorted by number, which is the order of the panes.
    std::vector<Seat*> seats;
    // The view bits in use, three per seat (render::Instance::views).
    std::uint32_t used_view_bits = 0;
    // Any character without a seat here: remote players and creatures.
    struct OtherCharacter {
        sim::CharacterId id = 0;
        sim::CharacterView previous;
        sim::CharacterView latest;
        render::Color color;
    };
    std::vector<OtherCharacter> other_characters;
};

} // namespace client
