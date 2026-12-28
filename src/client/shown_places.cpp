#include "client/shown_places.h"

#include "game/place_hash.h"
#include "game/place_maker.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace client {

namespace {

// Adding a place that came during play.
const work::Kind kPlaceWork("client.place");

// Works on any thread. Returns nothing if this build cannot make the dungeon. Makes no
// meshes for one with the hash `shown_hash`, which is what is drawn already.
std::optional<MadePlace> make_shown(game::SharedPlaces& places, script::Version version,
                                    const game::PlaceShown& shown,
                                    std::optional<std::uint64_t> shown_hash) {
    std::shared_ptr<const places::Place> place =
        shown.is_complete ? places.make(version, shown.id, shown.placement)
                          : places.make_exterior(version, shown.id, shown.placement);
    if (!place) {
        return std::nullopt;
    }
    const std::uint64_t hash = game::make_place_hash(*place);
    std::optional<view::PlaceMeshes> meshes;
    if (hash != shown_hash) {
        meshes = view::make_place_meshes(place->dungeon);
    }
    return MadePlace{.place = std::move(place), .hash = hash, .meshes = std::move(meshes)};
}

} // namespace

void ShownPlaces::set_base_level() {
    base_level_ = state_.level;
    base_piece_count_ = state_.level_meshes.pieces.size();
}

void ShownPlaces::use_scripts(script::Version version) {
    if (version == scripts_version_) {
        return;
    }
    scripts_version_ = version;
    for (const auto& [id, shown] : places_) {
        forget_pending_place(id);
        game::PlaceShown again{
            .id = id,
            .placement = shown.place->placement,
            .is_complete = shown.place->is_complete,
        };
        pending_places_.push_back({
            .id = id,
            .made = work::start_task(
                [places = state_.made_places, version, again = std::move(again),
                 hash = shown.hash] { return make_shown(*places, version, again, hash); }),
        });
    }
}

void ShownPlaces::add_place(const game::PlaceShown& place, std::vector<world::Area>& holes,
                            bool aside) {
    // Replace a pending place with the same id.
    forget_pending_place(place.id);
    if (!aside) {
        insert_place(make_shown(*state_.made_places, scripts_version_, place, std::nullopt), holes);
        return;
    }
    pending_places_.push_back({
        .id = place.id,
        .made = work::start_task(
            [places = state_.made_places, version = scripts_version_, place = place] {
                return make_shown(*places, version, place, std::nullopt);
            }),
    });
}

void ShownPlaces::remove_place(sim::ObjectId id, std::vector<world::Area>& holes) {
    forget_pending_place(id);
    erase_place(id, holes);
}

void ShownPlaces::finish_pending_places(std::vector<world::Area>& holes, bool all) {
    while (!pending_places_.empty() &&
           (all || (pending_places_.front().made.is_ready() && work::can_begin(kPlaceWork)))) {
        const work::ItemTimer timed(kPlaceWork);
        insert_place(pending_places_.front().made.take(), holes);
        pending_places_.pop_front();
    }
}

// Lets the unfinished work run out by itself.
void ShownPlaces::forget_pending_place(sim::ObjectId id) {
    for (auto each = pending_places_.begin(); each != pending_places_.end();) {
        if (each->id == id) {
            abandoned_places_.push_back(std::move(each->made));
            each = pending_places_.erase(each);
        } else {
            ++each;
        }
    }
    std::erase_if(abandoned_places_, [](const auto& made) { return made.is_ready(); });
}

// Reuses the mesh of a removed place if there is one.
render::MeshId ShownPlaces::add_place_mesh(render::PackedMesh mesh_data) {
    if (spare_meshes_.empty()) {
        return state_.renderer.add_mesh(std::move(mesh_data));
    }
    const render::MeshId mesh = spare_meshes_.back();
    spare_meshes_.pop_back();
    state_.renderer.replace_mesh(mesh, std::move(mesh_data));
    return mesh;
}

// Replaces any place with the same id.
void ShownPlaces::insert_place(std::optional<MadePlace> made, std::vector<world::Area>& holes) {
    if (!made || !made->meshes) {
        return;
    }
    std::shared_ptr<const places::Place>& place = made->place;
    view::PlaceMeshes& meshes = *made->meshes;
    const sim::ObjectId id = place->id;
    erase_place(id, holes);
    holes.append_range(place->outside.holes);
    ShownPlace shown{
        .place = std::move(place),
        .hash = made->hash,
        .origin = meshes.origin,
        .pieces = {},
        .places = {},
    };
    for (render::PackedMesh& mesh : meshes.pieces) {
        shown.pieces.push_back(add_place_mesh(std::move(mesh)));
    }
    for (render::PackedMesh& mesh : meshes.places) {
        shown.places.push_back(add_place_mesh(std::move(mesh)));
    }
    places_.insert_or_assign(id, std::move(shown));
    rebuild_level();
}

void ShownPlaces::erase_place(sim::ObjectId id, std::vector<world::Area>& holes) {
    const auto found = places_.find(id);
    if (found == places_.end()) {
        return;
    }
    const auto spare = [&](render::MeshId mesh) {
        state_.renderer.replace_mesh(mesh, render::PackedMesh{});
        spare_meshes_.push_back(mesh);
    };
    std::ranges::for_each(found->second.pieces, spare);
    std::ranges::for_each(found->second.places, spare);
    holes.append_range(found->second.place->outside.holes);
    places_.erase(found);
    rebuild_level();
}

// Builds the level again from the base level and the places.
void ShownPlaces::rebuild_level() {
    world::Level level = base_level_;
    state_.level_meshes.pieces.resize(base_piece_count_);
    for (const auto& [id, shown] : places_) {
        if (level.land) {
            level.land->holes.append_range(shown.place->outside.holes);
        }
        places::add_spaces(level, shown.place->dungeon);
        state_.level_meshes.pieces.push_back({
            .meshes = shown.pieces,
            .place_meshes = shown.places,
            .origin = shown.origin,
            .place = id,
        });
    }
    state_.level = std::move(level);
}

} // namespace client
