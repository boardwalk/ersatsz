#pragma once

#include "animation/body.h"
#include "animation/model.h"
#include "client/looks.h"
#include "render/math.h"
#include "sim/object.h"
#include "sim/sim.h"

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace client {

// The models of the characters and walking objects, moving as they do. They
// have a clock of their own, and the simulation knows nothing about them.
class Bodies {
public:
    // Call for each character in every frame. Does nothing if its look has no
    // model.
    void update(sim::ObjectId id, const Looks& looks, const sim::CharacterView& character,
                float seconds);

    // Forgets the ones that were not updated since the last call.
    void forget_missing();

    // Returns null for an object without a model.
    [[nodiscard]] const animation::Body* find(sim::ObjectId id) const;

private:
    struct Known {
        sim::LookModel look;
        const animation::Model* model = nullptr; // null if it cannot be loaded
        sim::Animation animation;
        animation::Playable playable;
        animation::Body body;
        bool is_updated = false;
    };

    const animation::Model* load_model(const std::string& file);
    animation::Playable find_clips(const Known& known);

    std::map<std::string, std::unique_ptr<animation::Model>> models_;
    std::map<sim::ObjectId, Known> known_;
    // The clips that were not found, to write each to the log once.
    std::set<std::string> missing_clips_;
};

} // namespace client
