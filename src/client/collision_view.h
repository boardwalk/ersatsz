#pragma once

#include "render/renderer.h"
#include "sim/collisions.h"
#include "sim/sim.h"
#include "view/level_view.h"

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace client {

// Draws the outlines of everything that collides, as the physics engine has
// it, for debugging. docs/simulation.md explains the colours.
class CollisionView {
public:
    explicit CollisionView(render::Renderer& renderer);

    // Call after every tick while the view is shown. `views` are the bits of
    // the views to draw in.
    void update(const sim::Simulation& simulation, std::uint32_t views);
    void hide();

private:
    // The mesh of a shape, kept while the shape is in use.
    struct Outline {
        sim::ShapeRef shape;
        render::MeshId mesh;
        bool is_used = false;
    };
    // The outline of something as it was before it, or something next to it,
    // disappeared.
    struct Ghost {
        sim::CollisionShape shape;
        int ticks_left = 0;
    };

    // Scripts often test something in one tick only, too short to see.
    struct ShownQuery {
        sim::Query query;
        int ticks_left = 0;
    };

    [[nodiscard]] render::MeshId get_mesh(const sim::ShapeRef& shape);
    void release_unused_meshes();
    void add_swept(const sim::CollisionShape& shape);
    void update_ghosts(const std::vector<sim::CollisionShape>& shapes);
    [[nodiscard]] render::Instance make_outline(const sim::ShapeRef& shape,
                                                const sim::ShapePlace& place, render::Color color);
    [[nodiscard]] render::Instance make_line(const world::Position& from, world::Vec3 offset,
                                             render::Color color) const;
    void add_query(const sim::Query& query, std::vector<render::Instance>& instances);
    void add_contact(const sim::Contact& contact, std::vector<render::Instance>& instances) const;

    render::Renderer& renderer_;
    // One metre along x.
    render::MeshId line_;
    render::MeshId cross_;
    std::map<const void*, Outline> outlines_;
    // The renderer cannot remove a mesh, so these are used again.
    std::vector<render::MeshId> free_meshes_;
    // Only the objects and characters of the last tick.
    std::vector<sim::CollisionShape> previous_;
    std::vector<Ghost> ghosts_;
    // Hit shapes of the last second, because some last too short to see.
    std::vector<Ghost> swept_;
    std::vector<ShownQuery> queries_;
    std::uint32_t views_ = 0;
    std::optional<view::InstanceSet> ground_;
    std::optional<view::InstanceSet> others_;
    int shown_ticks_ = 0; // for outlines and tests that stay
};

} // namespace client
