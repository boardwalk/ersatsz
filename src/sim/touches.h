#pragma once

#include "sim/body.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Collision/ContactListener.h>

#include <cstdint>
#include <functional>
#include <vector>

namespace sim {

// Remembers what each body touches while the physics engine steps. Jolt calls it in no
// certain order, and only on the thread that steps.
class TouchRecorder final : public JPH::ContactListener {
public:
    struct Found {
        std::uint32_t body = 0; // its index in the physics engine
        Touch touch;
    };

    void OnContactAdded(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& where,
                        JPH::ContactSettings& settings) override {
        add(a, b, where, settings);
    }
    void OnContactPersisted(const JPH::Body& a, const JPH::Body& b,
                            const JPH::ContactManifold& where,
                            JPH::ContactSettings& settings) override {
        add(a, b, where, settings);
    }

    // Returns one touch for each two bodies, by body and then by the other, and forgets them.
    [[nodiscard]] std::vector<Found> take();

private:
    void add(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& where,
             const JPH::ContactSettings& settings);

    std::vector<Found> found_;
};

} // namespace sim
