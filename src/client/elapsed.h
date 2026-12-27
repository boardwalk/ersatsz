#pragma once

namespace client {

// The seconds since the last frame. They differ while the game is slowed down
// (screen.game_speed).
struct Elapsed {
    float game = 0.0F; // for what moves with the simulation
    float real = 0.0F; // for what the player controls directly, such as the camera
};

} // namespace client
