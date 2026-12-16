#pragma once

#include "render/renderer.h"
#include "render/scene.h"
#include "world/position.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace client {

// Something the client can run and show: a world, how it is drawn, and how
// the player's devices reach it. The client's main loop only knows this.
class Stage {
public:
    Stage() = default;
    virtual ~Stage() = default;
    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;

    // An event from the window or one of the player's devices.
    virtual void handle(const SDL_Event& event) = 0;

    // Advances the world by one tick.
    virtual void tick() = 0;

    // What to draw now.
    [[nodiscard]] virtual render::Scene scene() const = 0;

    // A few words for the window's title.
    [[nodiscard]] virtual std::string status() const = 0;

    // Shows how things are made, or stops: the edges of every triangle drawn
    // over the picture. A stage with nothing of the kind takes no notice.
    virtual void show_wires(bool /*shown*/) {}

    // Puts the camera where a picture is wanted from: turned `yaw` radians
    // round, `pitch` radians above the horizon, `distance` metres from what
    // it looks at. A stage whose camera does not go round something takes no
    // notice.
    virtual void look(float /*yaw*/, float /*pitch*/, float /*distance*/) {}
};

// The first dungeon, with a character to run and jump around it. With `bot`,
// a bot plays instead of the player's devices.
std::unique_ptr<Stage> make_dungeon_stage(render::Renderer& renderer, bool bot);

// A dungeon made by rule from a seed (world/made_dungeon.h), the same way,
// in an envelope of so many columns eastwards, floors, and columns
// southwards. Nothing if that is too small for a dungeon, or too high.
std::unique_ptr<Stage> make_made_stage(render::Renderer& renderer, std::uint64_t seed,
                                       world::Cell shape, bool bot);

// A made-up stretch of land, with a character to run and jump around it. Its
// ground is blocks `block` cells on a side, and it is drawn in `levels` sizes
// of block, each reaching twice as far as the one before. The ground follows
// the character and the camera; `steady` has the drawing of it keep exactly
// in step, at the cost of a pause now and then, so that the same frame always
// shows the same thing.
std::unique_ptr<Stage> make_land_stage(render::Renderer& renderer, int block, int levels,
                                       bool steady);

// The land of a map, the same way, starting at `start`, or if that is
// nothing at a place chosen on the world that is kept in assets; with the
// first site of the world in it, near that place, whatever the start. With
// `bot`, a bot goes from the start to the top of the site's cutting, round
// its dungeon and out. Nothing if there is no map at `map_path`.
std::unique_ptr<Stage> make_world_stage(render::Renderer& renderer, const char* map_path,
                                        std::optional<world::Cell> start, int block, int levels,
                                        bool steady, bool bot);

// The physics test scene from src/tumble.
std::unique_ptr<Stage> make_tumble_stage(render::Renderer& renderer);

} // namespace client
