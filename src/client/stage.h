#pragma once

#include "render/renderer.h"
#include "render/scene.h"
#include "world/position.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace client {

// Something the client can run and show: a world, how it is drawn, and how
// the player's devices reach it. The client's main loop only knows this.
//
// Each frame, the stage is given the events that came, then ticked as many
// times as the clock says are due, then moved on to the frame and drawn.
// What happens in the game goes on in tick, and only there: it is the same
// on every machine. Everything that is only seen, the camera, things fading
// in and anything else that moves on screen without changing what happens,
// goes on in frame, by however long the frame was, as often as frames are
// drawn; and what moves in the game is drawn between its last two ticks.
class Stage {
public:
    Stage() = default;
    virtual ~Stage() = default;
    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;

    // An event from the window or one of the player's devices.
    virtual void handle(const SDL_Event& event) = 0;

    // Advances the game by one tick.
    virtual void tick() = 0;

    // Moves what is only seen on by `seconds`, and has what moves in the game
    // drawn `between` of the way from where the tick before the last left it
    // to where the last did: 1 draws it as the last tick left it.
    virtual void frame(float /*seconds*/, float /*between*/) {}

    // What to draw now.
    [[nodiscard]] virtual render::Scene scene() const = 0;

    // How things stand, a few words to a line, for the interface to show.
    [[nodiscard]] virtual std::vector<std::string> status() const = 0;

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

// How the world scene is set up.
struct WorldSetup {
    // The map the land is made from; whether it is made level everywhere,
    // 100 m above the sea, and not as the map makes it; and how it is
    // drawn: see make_land_stage.
    std::string map;
    bool level = true;
    int block = 4;
    int levels = 11;
    bool steady = false;
    // Which player plays, and where they come into the world if they are
    // new and that is asked for.
    std::uint64_t player = 1;
    std::optional<world::Cell> start;
    // The folder what has been placed in the world and the players are kept
    // in, if they are kept.
    std::optional<std::filesystem::path> keep;
    bool bot = false;
};

// The game: the land of a map, with what has been placed in it, and a
// player with their way through it. What has been placed and the player are
// read from where they are kept, if they are; a new player comes in at
// `start`, or if that is nothing the first at a place chosen on the world
// that is kept in assets and every other somewhere chosen by chance.
// Whenever the player goes into the dungeon of the site they are going to,
// the next is placed, and the world is kept. With `bot`, a bot walks the
// way. Nothing if there is no map, or what is kept cannot be read.
std::unique_ptr<Stage> make_world_stage(render::Renderer& renderer, const WorldSetup& setup);

// The physics test scene from src/tumble.
std::unique_ptr<Stage> make_tumble_stage(render::Renderer& renderer);

} // namespace client
