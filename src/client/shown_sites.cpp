#include "client/shown_sites.h"

#include "game/site_maker.h"
#include "logging/logging.h"

#include <algorithm>
#include <exception>
#include <memory>
#include <optional>
#include <utility>

namespace client {

namespace {

const logging::Tag kLog("client.sites");

// Adding a site placed during play.
const work::Kind kSiteWork("client.site");

// Works on any thread. Returns nothing if this build cannot make the dungeon.
std::optional<MadeSite> make_site(game::SharedSites& sites, const game::SiteShown& shown) {
    try {
        MadeSite made{
            .site = shown.is_complete
                        ? sites.make(shown.number, shown.placement)
                        : std::make_shared<const places::PlacedSite>(
                              places::make_placed_exterior(shown.number, shown.placement)),
            .meshes = {},
        };
        if (!made.site) {
            return std::nullopt;
        }
        made.meshes = view::make_site_meshes(made.site->dungeon);
        return made;
    } catch (const std::exception& error) {
        logging::log_error(kLog, "could not make site {}: {}", shown.number, error.what());
        return std::nullopt;
    }
}

} // namespace

void ShownSites::set_base_level() {
    base_level_ = state_.level;
    base_piece_count_ = state_.level_meshes.pieces.size();
}

void ShownSites::add_site(const game::SiteShown& site, std::vector<world::Box>& holes, bool aside) {
    // Replace a pending site with the same number.
    forget_pending_site(site.number);
    if (!aside) {
        insert_site(make_site(*state_.made_sites, site), holes);
        return;
    }
    pending_sites_.push_back({
        .number = site.number,
        .made = work::start_task(
            [sites = state_.made_sites, site = site] { return make_site(*sites, site); }),
    });
}

void ShownSites::remove_site(std::uint32_t number, std::vector<world::Box>& holes) {
    forget_pending_site(number);
    erase_site(number, holes);
}

void ShownSites::finish_pending_sites(std::vector<world::Box>& holes, bool all) {
    while (!pending_sites_.empty() &&
           (all || (pending_sites_.front().made.is_ready() && work::can_begin(kSiteWork)))) {
        const work::ItemTimer timed(kSiteWork);
        insert_site(pending_sites_.front().made.take(), holes);
        pending_sites_.pop_front();
    }
}

// Lets the unfinished work run out by itself.
void ShownSites::forget_pending_site(std::uint32_t number) {
    for (auto each = pending_sites_.begin(); each != pending_sites_.end();) {
        if (each->number == number) {
            abandoned_sites_.push_back(std::move(each->made));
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
void ShownSites::insert_site(std::optional<MadeSite> made, std::vector<world::Box>& holes) {
    if (!made) {
        return;
    }
    auto& [site, meshes] = *made;
    const std::uint32_t number = site->number;
    erase_site(number, holes);
    holes.push_back(site->hole);
    ShownSite shown{
        .site = std::move(site),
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
    sites_.insert_or_assign(number, std::move(shown));
    rebuild_level();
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
    holes.push_back(found->second.site->hole);
    sites_.erase(found);
    rebuild_level();
}

// Builds the level again from the base level and the sites.
void ShownSites::rebuild_level() {
    world::Level level = base_level_;
    state_.level_meshes.pieces.resize(base_piece_count_);
    for (const auto& [number, shown] : sites_) {
        if (level.land) {
            level.land->holes.push_back(shown.site->hole);
        }
        places::add_spaces(level, shown.site->dungeon);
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
