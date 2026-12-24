#include "client/shown_sites.h"

#include "places/places.h"

#include <algorithm>
#include <utility>

namespace client {

namespace {

// Building the meshes of a site placed during play.
const work::Kind kSiteWork("client.site");

} // namespace

void ShownSites::set_base_level() {
    base_level_ = state_.level;
    base_piece_count_ = state_.level_meshes.pieces.size();
}

void ShownSites::add_site(const game::SiteShown& site, std::vector<world::Box>& holes, bool aside) {
    // Replace a pending site with the same number.
    forget_pending_site(site.site.number);
    if (!aside) {
        insert_site(site, view::make_site_meshes(site.site.dungeon), holes);
        return;
    }
    pending_sites_.push_back({
        .placed = site,
        .meshes =
            work::start_task([made = site.site.dungeon] { return view::make_site_meshes(made); }),
    });
}

void ShownSites::remove_site(std::uint32_t number, std::vector<world::Box>& holes) {
    forget_pending_site(number);
    erase_site(number, holes);
}

void ShownSites::finish_pending_sites(std::vector<world::Box>& holes, bool all) {
    while (!pending_sites_.empty() &&
           (all || (pending_sites_.front().meshes.is_ready() && work::can_begin(kSiteWork)))) {
        const work::ItemTimer timed(kSiteWork);
        insert_site(pending_sites_.front().placed, pending_sites_.front().meshes.take(), holes);
        pending_sites_.pop_front();
    }
}

// Lets the unfinished work run out by itself.
void ShownSites::forget_pending_site(std::uint32_t number) {
    for (auto each = pending_sites_.begin(); each != pending_sites_.end();) {
        if (each->placed.site.number == number) {
            abandoned_sites_.push_back(std::move(each->meshes));
            each = pending_sites_.erase(each);
        } else {
            ++each;
        }
    }
    std::erase_if(abandoned_sites_, [](const auto& made) { return made.is_ready(); });
}

// Reuses the mesh of a removed site if there is one.
render::MeshId ShownSites::add_site_mesh(render::PackedMesh mesh_data) {
    if (spare_meshes_.empty()) {
        return state_.renderer.add_mesh(std::move(mesh_data));
    }
    const render::MeshId mesh = spare_meshes_.back();
    spare_meshes_.pop_back();
    state_.renderer.replace_mesh(mesh, std::move(mesh_data));
    return mesh;
}

// Replaces any site with the same number.
void ShownSites::insert_site(const game::SiteShown& placed, view::SiteMeshes meshes,
                             std::vector<world::Box>& holes) {
    erase_site(placed.site.number, holes);
    ShownSite shown{
        .site = placed.site,
        .origin = meshes.origin,
        .pieces = {},
        .places = {},
    };
    for (render::PackedMesh& mesh : meshes.pieces) {
        shown.pieces.push_back(add_site_mesh(std::move(mesh)));
    }
    for (render::PackedMesh& mesh : meshes.places) {
        shown.places.push_back(add_site_mesh(std::move(mesh)));
    }
    sites_.insert_or_assign(placed.site.number, std::move(shown));
    rebuild_level();
    holes.push_back(placed.site.hole);
}

void ShownSites::erase_site(std::uint32_t number, std::vector<world::Box>& holes) {
    const auto found = sites_.find(number);
    if (found == sites_.end()) {
        return;
    }
    const auto spare = [&](render::MeshId mesh) {
        state_.renderer.replace_mesh(mesh, render::PackedMesh{});
        spare_meshes_.push_back(mesh);
    };
    std::ranges::for_each(found->second.pieces, spare);
    std::ranges::for_each(found->second.places, spare);
    holes.push_back(found->second.site.hole);
    sites_.erase(found);
    rebuild_level();
}

// Builds the level again from the base level and the sites.
void ShownSites::rebuild_level() {
    world::Level level = base_level_;
    state_.portals.assign(level.portals.begin(), level.portals.end());
    state_.level_meshes.pieces.resize(base_piece_count_);
    for (const auto& [number, shown] : sites_) {
        if (level.land) {
            level.land->holes.push_back(shown.site.hole);
        }
        places::add_spaces(level, shown.site.dungeon);
        state_.portals.append_range(shown.site.dungeon.portals);
        state_.level_meshes.pieces.push_back({
            .meshes = shown.pieces,
            .place_meshes = shown.places,
            .origin = shown.origin,
            .site = number,
        });
    }
    state_.level = std::move(level);
}

} // namespace client
