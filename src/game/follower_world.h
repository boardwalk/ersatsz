#pragma once

#include "game/messages.h"
#include "game/place_maker.h"
#include "game/simulation_types.h"
#include "places/places.h"
#include "script/scripts.h"
#include "world/level.h"

#include <map>
#include <memory>

namespace game {

// `land` is read each time ground is made, and must outlive the result.
sim::GroundSource make_land_ground(const world::Land& land);

// `places` must outlive the result.
std::unique_ptr<Simulation> make_simulation(const world::Level& level, const places::Places* places,
                                            sim::Kinds kinds);
// Cuts the land open where places are made.
void cut_land(world::Level& level, const std::map<sim::ObjectId, places::KnownPlace>& places);

// A client's copy of the world, kept in step by the host's changes and inputs.
// A physics::Runtime must outlive it.
class FollowerWorld {
public:
    explicit FollowerWorld(const WorldInfo& world);

    // Loads them, so that a later change can switch to them.
    void add_scripts(script::Version version, const script::SharedScripts& scripts);

    // False while the scripts that it switches to have not come.
    [[nodiscard]] bool has_scripts_for(const Change& change) const;

    // Returns false if the change does not fit this world.
    [[nodiscard]] bool apply_change(const Change& change);

    void step(const Inputs& inputs);

    // Empties the simulation.
    void reset_to_tick(timing::Tick tick);
    void put_part(Part part);
    void drop_part(PartId part);
    void keep_only(const std::vector<PartId>& parts);

    // Returns false on failure.
    [[nodiscard]] bool copy_from(const FollowerWorld& other);

    [[nodiscard]] const Simulation& get_simulation() const {
        return *simulation_;
    }
    // The land has a hole at each place.
    [[nodiscard]] const world::Level& get_level() const {
        return level_;
    }

private:
    // One for each type of change, or apply_change does not compile.
    [[nodiscard]] bool apply(const CharacterAdded& change);
    [[nodiscard]] bool apply(const CharacterRemoved& change);
    [[nodiscard]] bool apply(const ContentsAdded& change);
    [[nodiscard]] bool apply(const PartitionMessage& change);
    [[nodiscard]] bool apply(const RequestMade& change);
    [[nodiscard]] bool apply(const PlaceComing& change);
    [[nodiscard]] bool apply(const PlaceAdded& sited);
    [[nodiscard]] bool apply(const PlaceRemoved& change);
    [[nodiscard]] bool apply(const ModesSet& change);
    [[nodiscard]] bool apply(const IdsGranted& change);
    [[nodiscard]] bool apply(const ScriptsSwitched& change);
    [[nodiscard]] bool apply(const ClockSet& change);
    void update_places(const std::vector<world::Area>& changed);
    [[nodiscard]] bool replace_scripts(script::Version version);

    world::Level level_;
    places::Places places_;
    PlaceMaker place_maker_;
    std::map<script::Version, sim::SharedKinds> coming_kinds_;
    std::unique_ptr<Simulation> simulation_;
};

} // namespace game
