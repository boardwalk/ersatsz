#pragma once

#include "bindings/bindings.h"

// Everything a player can do with their devices that can be bound, and what
// each is bound to unless they say otherwise (bindings/bindings.h).
//
// Not here yet, but still told by their buttons where they are done, since
// they are held, tapped or done with another button held: leaving and going
// back to the start (level_stage.cpp), and turning the camera with the mouse
// and clicking to swing it behind (camera.cpp).
namespace client {

// The window's own, whatever is going on in the game: over every other layer.
inline const bindings::Layer kWindowLayer("window", "Whatever is going on in the game.");
// F1 does this too, whatever is bound, so that it can always be done.
inline const bindings::Action kShowSettings(kWindowLayer, "show_settings", bindings::Kind::Button,
                                            {"pad:start"},
                                            "show or hide the settings, as F1 always does");
inline const bindings::Action kTakeScreenshot(kWindowLayer, "take_screenshot",
                                              bindings::Kind::Button, {"key:f12"},
                                              "keep a picture of the game");

inline const bindings::Layer kWorldLayer("world", "Playing in the world.");
inline const bindings::Action kMove(kWorldLayer, "move", bindings::Kind::Direction,
                                    {"pad:left_stick", "keys:w,a,s,d", "keys:up,left,down,right"},
                                    "run");
inline const bindings::Action kLook(kWorldLayer, "look", bindings::Kind::Direction,
                                    {"pad:right_stick"}, "turn the camera");
inline const bindings::Action kLookBehind(kWorldLayer, "look_behind", bindings::Kind::Button,
                                          {"pad:r3"}, "swing the camera behind the character");
inline const bindings::Action kZoomIn(kWorldLayer, "zoom_in", bindings::Kind::Button,
                                      {"mouse:wheel_up"}, "bring the camera nearer");
inline const bindings::Action kZoomOut(kWorldLayer, "zoom_out", bindings::Kind::Button,
                                       {"mouse:wheel_down"}, "take the camera farther out");
inline const bindings::Action kJump(kWorldLayer, "jump", bindings::Kind::Button,
                                    {"pad:south", "key:space"}, "jump; fly up");
inline const bindings::Action kDown(kWorldLayer, "down", bindings::Kind::Button,
                                    {"pad:east", "key:c"}, "fly down");
inline const bindings::Action kFly(kWorldLayer, "fly", bindings::Kind::Button,
                                   {"pad:north", "key:f"}, "start or stop flying, if allowed");
inline const bindings::Action kOpenMap(kWorldLayer, "open_map", bindings::Kind::Button,
                                       {"pad:dpad_up", "key:m"}, "look at the map");

// Over the world's: what is not bound here does what it does in the world.
inline const bindings::Layer kMapLayer("map", "Looking at the map. What is bound to nothing here\n"
                                              "does what it does in the world.");
inline const bindings::Action kCloseMap(kMapLayer, "close_map", bindings::Kind::Button,
                                        {"pad:dpad_up", "key:m"}, "go back to playing");
inline const bindings::Action kMapLook(kMapLayer, "look", bindings::Kind::Direction,
                                       {"pad:right_stick"}, "turn the map");
inline const bindings::Action kMapZoomIn(kMapLayer, "zoom_in", bindings::Kind::Button,
                                         {"mouse:wheel_up"}, "look from nearer");
inline const bindings::Action kMapZoomOut(kMapLayer, "zoom_out", bindings::Kind::Button,
                                          {"mouse:wheel_down"}, "look from farther out");

} // namespace client
