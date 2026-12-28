#pragma once

#include "client/stage_state.h"
#include "game/messages.h"
#include "places/places.h"
#include "render/renderer.h"
#include "view/level_view.h"
#include "work/work.h"
#include "world/level.h"
#include "world/pieces.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace client {

// A place with its dungeon, and the meshes to draw it with.
struct MadePlace {
    std::shared_ptr<const places::Place> place;
    std::uint64_t hash = 0;
    // Empty if it is the same as what was shown.
    std::optional<view::PlaceMeshes> meshes;
};

// The places that the host has shown, added to the level and its meshes. The
// functions add the land that has to be rebuilt to `holes`.
class ShownPlaces {
public:
    explicit ShownPlaces(StageState& state) : state_(state) {}

    // Call once the level is there, without any places.
    void set_base_level();

    // Makes the places again with the scripts of another version, on another thread.
    // Those that come out the same keep their meshes.
    void use_scripts(std::uint32_t version);

    // Replaces any place with the same id. With `aside`, it is made on
    // another thread.
    void add_place(const game::PlaceShown& place, std::vector<world::Box>& holes, bool aside);

    // Adds pending places in the order they were placed. With `all`, waits for
    // every one instead of stopping when the frame is out of time.
    void finish_pending_places(std::vector<world::Box>& holes, bool all);

    void remove_place(places::PlaceId id, std::vector<world::Box>& holes);

private:
    struct PendingPlace {
        places::PlaceId id = 0;
        work::Task<std::optional<MadePlace>> made;
    };

    struct ShownPlace {
        std::shared_ptr<const places::Place> place;
        std::uint64_t hash = 0;
        world::Cell origin;
        std::vector<render::MeshId> pieces;
        std::vector<render::MeshId> places;
    };

    void forget_pending_place(places::PlaceId id);
    [[nodiscard]] render::MeshId add_place_mesh(render::PackedMesh mesh_data);
    void insert_place(std::optional<MadePlace> made, std::vector<world::Box>& holes);
    void erase_place(places::PlaceId id, std::vector<world::Box>& holes);
    void rebuild_level();

    StageState& state_;
    std::uint32_t scripts_version_ = 0;
    std::deque<PendingPlace> pending_places_;
    // Work that was cancelled but has not finished.
    std::vector<work::Task<std::optional<MadePlace>>> abandoned_places_;
    // The level without any places, and the number of meshes it has.
    world::Level base_level_;
    std::size_t base_piece_count_ = 0;
    std::map<places::PlaceId, ShownPlace> places_;
    std::vector<render::MeshId> spare_meshes_;
};

} // namespace client
