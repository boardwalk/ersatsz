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

// A site with its dungeon, and the meshes to draw it with.
struct MadeSite {
    std::shared_ptr<const places::PlacedSite> site;
    view::SiteMeshes meshes;
};

// The sites that the host has shown, added to the level and its meshes. The
// functions add the land that has to be rebuilt to `holes`.
class ShownSites {
public:
    explicit ShownSites(StageState& state) : state_(state) {}

    // Call once the level is there, without any sites.
    void set_base_level();

    // Replaces any site with the same number. With `aside`, it is made on
    // another thread.
    void add_site(const game::SiteShown& site, std::vector<world::Box>& holes, bool aside);

    // Adds pending sites in the order they were placed. With `all`, waits for
    // every one instead of stopping when the frame is out of time.
    void finish_pending_sites(std::vector<world::Box>& holes, bool all);

    void remove_site(std::uint32_t number, std::vector<world::Box>& holes);

private:
    struct PendingSite {
        std::uint32_t number = 0;
        work::Task<std::optional<MadeSite>> made;
    };

    struct ShownSite {
        std::shared_ptr<const places::PlacedSite> site;
        world::Cell origin;
        std::vector<render::MeshId> pieces;
        std::vector<render::MeshId> places;
    };

    void forget_pending_site(std::uint32_t number);
    [[nodiscard]] render::MeshId add_site_mesh(render::PackedMesh mesh_data);
    void insert_site(std::optional<MadeSite> made, std::vector<world::Box>& holes);
    void erase_site(std::uint32_t number, std::vector<world::Box>& holes);
    void rebuild_level();

    StageState& state_;
    std::deque<PendingSite> pending_sites_;
    // Work that was cancelled but has not finished.
    std::vector<work::Task<std::optional<MadeSite>>> abandoned_sites_;
    // The level without any sites, and the number of meshes it has.
    world::Level base_level_;
    std::size_t base_piece_count_ = 0;
    std::map<std::uint32_t, ShownSite> sites_;
    std::vector<render::MeshId> spare_meshes_;
};

} // namespace client
