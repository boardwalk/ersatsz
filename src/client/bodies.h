#pragma once

#include "animation/body.h"
#include "animation/model.h"
#include "client/looks.h"
#include "render/math.h"
#include "render/renderer.h"
#include "sim/object.h"
#include "sim/sim.h"

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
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

    // Adds the boxes of an object's model, which stands at `place`. Adds nothing
    // for an object without a model.
    void add_instances(sim::ObjectId id, const render::Mat4& place, Frame frame,
                       render::MeshId cube, std::vector<render::Instance>& instances) const;

private:
    struct Known {
        sim::LookModel look;
        const animation::Model* model = nullptr; // null if it cannot be loaded
        // For each attached box of the look.
        std::vector<std::optional<std::size_t>> bones;
        std::vector<sim::Animation> animations;
        std::vector<animation::Playable> playables;
        animation::Body body;
        bool is_updated = false;
    };

    const animation::Model* load_model(const std::string& file);
    std::optional<std::size_t> find_bone(const Known& known, const std::string& name);
    void report_missing(const Known& known, const std::string& name);
    animation::Playable find_clips(const Known& known, const sim::Animation& animation);

    std::map<std::string, std::unique_ptr<animation::Model>> models_;
    std::map<sim::ObjectId, Known> known_;
    // The clips and bones that were not found, to write each to the log once.
    std::set<std::string> missing_;
};

} // namespace client
