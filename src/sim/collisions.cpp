#include "sim/collisions.h"

#include "sim/convert.h"
#include "sim/queries.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/Collision/TransformedShape.h>

#include <array>
#include <cstddef>
#include <vector>

namespace sim {

ShapeRef make_shape_ref(const JPH::Shape* shape) {
    shape->AddRef();
    return {shape, [](const JPH::Shape* each) { each->Release(); }};
}

std::vector<world::Vec3> make_triangles(const ShapeRef& shape) {
    // Only the parts of a compound have triangles.
    const JPH::AABox everywhere = JPH::AABox::sBiggest();
    JPH::AllHitCollisionCollector<JPH::TransformedShapeCollector> parts;
    shape->CollectTransformedShapes(everywhere, JPH::Vec3::sZero(), JPH::Quat::sIdentity(),
                                    JPH::Vec3::sOne(), {}, parts, {});
    constexpr int kBatch = JPH::Shape::cGetTrianglesMinTrianglesRequested;
    std::array<JPH::Float3, std::size_t{3} * kBatch> corners;
    std::vector<world::Vec3> triangles;
    for (const JPH::TransformedShape& part : parts.mHits) {
        JPH::TransformedShape::GetTrianglesContext context;
        part.GetTrianglesStart(context, everywhere, JPH::RVec3::sZero());
        while (true) {
            const int count = part.GetTrianglesNext(context, kBatch, corners.data());
            if (count == 0) {
                break;
            }
            for (std::size_t i = 0; i < static_cast<std::size_t>(count) * 3; ++i) {
                triangles.push_back(convert_from_jolt(JPH::Vec3(corners.at(i))));
            }
        }
    }
    return triangles;
}

} // namespace sim
