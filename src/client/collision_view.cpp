#include "client/collision_view.h"

#include "render/shapes.h"
#include "world/position.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <utility>

namespace client {

namespace {

constexpr render::Color kGroundLines{0.03F, 0.25F, 1.0F};
constexpr render::Color kObjectLines{1.0F, 0.35F, 0.02F};
constexpr render::Color kCharacterLines{1.0F, 0.85F, 0.05F};
constexpr render::Color kHitShapeLines{0.0F, 0.9F, 1.0F};
constexpr render::Color kGhostLines{1.0F, 1.0F, 1.0F};
constexpr render::Color kContactLines{1.0F, 0.02F, 0.02F};
constexpr render::Color kHitLines{1.0F, 0.05F, 0.8F};
constexpr render::Color kMissLines{0.35F, 0.1F, 0.45F};

// Whatever is this near to something that disappears leaves its outline too,
// to show how they touched.
constexpr float kGhostReach = 3.0F;

constexpr float kCrossSize = 0.06F;
constexpr float kNormalLength = 0.35F;

render::Vec3 convert_to_render(world::Vec3 value) {
    return {value.x, value.y, value.z};
}

float measure_length(world::Vec3 offset) {
    return std::hypot(offset.x, offset.y, offset.z);
}

bool is_same_object(const sim::CollisionShape& a, const sim::CollisionShape& b) {
    return a.kind == b.kind && a.id == b.id;
}

} // namespace

CollisionView::CollisionView(render::Renderer& renderer)
    : renderer_(renderer), line_(renderer.add_mesh(render::make_lines(std::array{
                               render::Vec3(0.0F, 0.0F, 0.0F),
                               render::Vec3(1.0F, 0.0F, 0.0F),
                           }))),
      cross_(renderer.add_mesh(render::make_lines(std::array{
          render::Vec3(-kCrossSize, 0.0F, 0.0F),
          render::Vec3(kCrossSize, 0.0F, 0.0F),
          render::Vec3(0.0F, -kCrossSize, 0.0F),
          render::Vec3(0.0F, kCrossSize, 0.0F),
          render::Vec3(0.0F, 0.0F, -kCrossSize),
          render::Vec3(0.0F, 0.0F, kCrossSize),
      }))) {}

void CollisionView::update(const sim::Simulation& simulation, std::uint32_t views) {
    if (!ground_ || views != views_) {
        views_ = views;
        ground_.emplace(renderer_, render::Group::Lines, views);
        others_.emplace(renderer_, render::Group::LinesOnTop, views);
    }
    // A second.
    shown_ticks_ = static_cast<int>(simulation.get_tick_rate().get_per_second());
    const sim::Collisions collisions = simulation.get_collisions();
    update_ghosts(collisions.shapes);
    std::erase_if(swept_, [](Ghost& each) { return --each.ticks_left <= 0; });
    std::vector<render::Instance> ground;
    std::vector<render::Instance> others;
    others.reserve(ghosts_.size() + collisions.shapes.size());
    for (const Ghost& ghost : ghosts_) {
        others.push_back(make_outline(ghost.shape.shape, ghost.shape.place, kGhostLines));
    }
    for (const sim::CollisionShape& each : collisions.shapes) {
        switch (each.kind) {
        case sim::CollisionShape::Kind::Ground:
            ground.push_back(make_outline(each.shape, each.place, kGroundLines));
            break;
        case sim::CollisionShape::Kind::Still:
            others.push_back(make_outline(each.shape, each.place, kObjectLines));
            break;
        case sim::CollisionShape::Kind::Moving:
            others.push_back(make_outline(each.shape, each.place, kCharacterLines));
            break;
        case sim::CollisionShape::Kind::Hit:
            add_swept(each);
            break;
        }
    }
    for (const Ghost& each : swept_) {
        others.push_back(make_outline(each.shape.shape, each.shape.place, kHitShapeLines));
    }
    std::erase_if(queries_, [](ShownQuery& each) { return --each.ticks_left <= 0; });
    for (const sim::Query& query : collisions.queries) {
        // A test made in every tick, such as for the ground, would leave a trail.
        constexpr float kSame = 0.05F; // metres
        const auto repeated = std::ranges::find_if(queries_, [&](const ShownQuery& each) {
            return each.ticks_left == shown_ticks_ - 1 &&
                   measure_length(each.query.offset - query.offset) < kSame &&
                   (each.query.shape == nullptr) == (query.shape == nullptr);
        });
        if (repeated != queries_.end()) {
            queries_.erase(repeated);
        }
        queries_.push_back({.query = query, .ticks_left = shown_ticks_});
    }
    for (const ShownQuery& each : queries_) {
        add_query(each.query, others);
    }
    for (const sim::Contact& contact : collisions.contacts) {
        add_contact(contact, others);
    }
    if (ground_ && others_) {
        ground_->update(std::move(ground));
        others_->update(std::move(others));
    }
    release_unused_meshes();
}

void CollisionView::hide() {
    ground_.reset();
    others_.reset();
    previous_.clear();
    ghosts_.clear();
    swept_.clear();
    queries_.clear();
    release_unused_meshes();
}

render::MeshId CollisionView::get_mesh(const sim::ShapeRef& shape) {
    const auto [found, is_new] = outlines_.try_emplace(shape.get());
    Outline& outline = found->second;
    outline.is_used = true;
    if (is_new) {
        std::vector<render::Vec3> corners;
        for (const world::Vec3 corner : sim::make_triangles(shape)) {
            corners.push_back(convert_to_render(corner));
        }
        const render::MeshData edges = render::make_edges(corners);
        outline.shape = shape;
        if (free_meshes_.empty()) {
            outline.mesh = renderer_.add_mesh(edges);
        } else {
            outline.mesh = free_meshes_.back();
            free_meshes_.pop_back();
            renderer_.replace_mesh(outline.mesh, edges);
        }
    }
    return outline.mesh;
}

void CollisionView::release_unused_meshes() {
    std::erase_if(outlines_, [&](auto& each) {
        Outline& outline = each.second;
        if (std::exchange(outline.is_used, false)) {
            return false;
        }
        free_meshes_.push_back(outline.mesh);
        return true;
    });
}

void CollisionView::update_ghosts(const std::vector<sim::CollisionShape>& shapes) {
    for (Ghost& ghost : ghosts_) {
        ghost.ticks_left -= 1;
    }
    std::erase_if(ghosts_, [](const Ghost& each) { return each.ticks_left <= 0; });
    std::vector<sim::CollisionShape> gone;
    for (const sim::CollisionShape& before : previous_) {
        // Hit shapes come and go all the time.
        if (before.kind != sim::CollisionShape::Kind::Hit &&
            std::ranges::none_of(shapes, [&](const sim::CollisionShape& each) {
                return is_same_object(each, before);
            })) {
            gone.push_back(before);
        }
    }
    for (const sim::CollisionShape& before : previous_) {
        if (std::ranges::any_of(gone, [&](const sim::CollisionShape& each) {
                return measure_length(world::get_offset(each.place.position,
                                                        before.place.position)) < kGhostReach;
            })) {
            ghosts_.push_back({.shape = before, .ticks_left = shown_ticks_});
        }
    }
    previous_.clear();
    std::ranges::copy_if(shapes, std::back_inserter(previous_), [](const auto& each) {
        return each.kind != sim::CollisionShape::Kind::Ground;
    });
}

void CollisionView::add_swept(const sim::CollisionShape& shape) {
    // One that stays in place needs a single outline.
    std::erase_if(swept_, [&](const Ghost& each) {
        const sim::ShapePlace& place = each.shape.place;
        return is_same_object(each.shape, shape) && place.orientation == shape.place.orientation &&
               measure_length(world::get_offset(place.position, shape.place.position)) == 0.0F;
    });
    swept_.push_back({.shape = shape, .ticks_left = shown_ticks_});
}

render::Instance CollisionView::make_outline(const sim::ShapeRef& shape,
                                             const sim::ShapePlace& place, render::Color color) {
    const view::Anchor anchor = view::get_anchor(place.position);
    const auto [x, y, z, w] = place.orientation;
    return {
        .mesh = get_mesh(shape),
        .origin = anchor.corner,
        .transform = render::make_transform(
            convert_to_render(world::get_offset(anchor.from, place.position)),
            render::Quat(x, y, z, w), {1.0F, 1.0F, 1.0F}),
        .color = color,
    };
}

render::Instance CollisionView::make_line(const world::Position& from, world::Vec3 offset,
                                          render::Color color) const {
    const view::Anchor anchor = view::get_anchor(from);
    const world::Vec3 start = world::get_offset(anchor.from, from);
    // The mesh only has x.
    render::Mat4 transform = render::make_transform(convert_to_render(start), {}, {});
    transform.get(0, 0) = offset.x;
    transform.get(0, 1) = offset.y;
    transform.get(0, 2) = offset.z;
    return {
        .mesh = line_,
        .origin = anchor.corner,
        .transform = transform,
        .color = color,
    };
}

void CollisionView::add_query(const sim::Query& query, std::vector<render::Instance>& instances) {
    const render::Color color = query.has_hit ? kHitLines : kMissLines;
    const world::Vec3 reached = query.offset * query.fraction;
    instances.push_back(make_line(query.from, reached, color));
    if (query.shape != nullptr) {
        instances.push_back(make_outline(
            query.shape, {.position = world::add_offset(query.from, reached), .orientation = {}},
            color));
    }
}

void CollisionView::add_contact(const sim::Contact& contact,
                                std::vector<render::Instance>& instances) const {
    render::Instance cross = make_line(contact.position, {1.0F, 0.0F, 0.0F}, kContactLines);
    cross.mesh = cross_;
    cross.transform.get(1, 1) = 1.0F;
    cross.transform.get(2, 2) = 1.0F;
    instances.push_back(cross);
    instances.push_back(make_line(contact.position, contact.normal * kNormalLength, kContactLines));
}

} // namespace client
