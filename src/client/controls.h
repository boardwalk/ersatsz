#pragma once

#include "bindings/bindings.h"

// Everything a player can do with their devices that can be bound, and what
// each is bound to unless they say otherwise (bindings/bindings.h).
namespace client {

// The window's own, whatever is going on in the game: over every other layer.
inline const bindings::Layer kWindowLayer("window", "Whatever is going on in the game.");
// F1 does this too, whatever is bound, so that it can always be done.
inline const bindings::Action kShowMenu(kWindowLayer, "show_menu", bindings::Kind::Button,
                                        {"pad:start"}, "open or close the menu, as F1 always does");
inline const bindings::Action kTakeScreenshot(kWindowLayer, "take_screenshot",
                                              bindings::Kind::Button, {"key:f12"},
                                              "keep a picture of the game");

inline const bindings::Action kToggleFullscreen(kWindowLayer, "toggle_fullscreen",
                                                bindings::Kind::Button,
                                                {"key:f11", "key:left_alt+return"},
                                                "fill the screen, or go back to a window");

inline const bindings::Layer kWorldLayer("world", "Playing in the world.");
inline const bindings::Action kMove(kWorldLayer, "move", bindings::Kind::Direction,
                                    {"pad:left_stick", "keys:w,a,s,d", "keys:up,left,down,right"},
                                    "run");
inline const bindings::Action kLook(kWorldLayer, "look", bindings::Kind::Look,
                                    {"pad:right_stick", "mouse:right+motion"}, "turn the camera");
inline const bindings::Action kLookBehind(kWorldLayer, "look_behind", bindings::Kind::Button,
                                          {"pad:r3", "mouse:right (tap)"},
                                          "swing the camera behind the character");
inline const bindings::Action kZoomIn(kWorldLayer, "zoom_in", bindings::Kind::Button,
                                      {"mouse:wheel_up"}, "bring the camera nearer");
inline const bindings::Action kZoomOut(kWorldLayer, "zoom_out", bindings::Kind::Button,
                                       {"mouse:wheel_down"}, "take the camera farther out");
inline const bindings::Action kJump(kWorldLayer, "jump", bindings::Kind::Button,
                                    {"pad:south", "key:space"}, "jump; fly up");
inline const bindings::Action kUse(kWorldLayer, "use", bindings::Kind::Button,
                                   {"pad:west", "key:e"}, "use what is in front of you");
inline const bindings::Action kOpenInventory(kWorldLayer, "open_inventory", bindings::Kind::Button,
                                             {"pad:dpad_down", "key:i"},
                                             "look at what you are carrying");
inline const bindings::Action kDown(kWorldLayer, "down", bindings::Kind::Button,
                                    {"pad:east", "key:c"}, "fly down");
inline const bindings::Action kFly(kWorldLayer, "fly", bindings::Kind::Button,
                                   {"pad:north", "key:f"}, "start or stop flying, if allowed");
inline const bindings::Action kGoBack(kWorldLayer, "go_back", bindings::Kind::Button,
                                      {"pad:back", "key:r"}, "go back to the start, if allowed");
inline const bindings::Action kLeave(kWorldLayer, "leave", bindings::Kind::Button,
                                     {"pad:back (hold 1)", "key:backspace (hold 1)"},
                                     "leave the game to the others playing here");
inline const bindings::Action kOpenMap(kWorldLayer, "open_map", bindings::Kind::Button,
                                       {"pad:dpad_up", "key:m"}, "look at the map");

// Over the world's: what is not bound here does what it does in the world.
inline const bindings::Layer kMapLayer("map", "Looking at the map. What is bound to nothing here\n"
                                              "does what it does in the world.");
inline const bindings::Action kCloseMap(kMapLayer, "close_map", bindings::Kind::Button,
                                        {"pad:dpad_up", "key:m"}, "go back to playing");
inline const bindings::Action kMapLook(kMapLayer, "look", bindings::Kind::Look,
                                       {"pad:right_stick", "mouse:right+motion"}, "turn the map");
inline const bindings::Action kMapZoomIn(kMapLayer, "zoom_in", bindings::Kind::Button,
                                         {"mouse:wheel_up"}, "look from nearer");
inline const bindings::Action kMapZoomOut(kMapLayer, "zoom_out", bindings::Kind::Button,
                                          {"mouse:wheel_down"}, "look from farther out");

// Only what closes it: what is done in it is the window's (the interface's
// inventory_panel.luau), and what is bound to nothing here does nothing.
inline const bindings::Layer kInventoryLayer("inventory", "Looking at what you are carrying.");
inline const bindings::Action kCloseInventory(kInventoryLayer, "close_inventory",
                                              bindings::Kind::Button, {"key:i"},
                                              "stop looking at what you are carrying");

} // namespace client
