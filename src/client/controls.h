#pragma once

#include "bindings/bindings.h"

// Every bindable action and its default bindings (bindings/bindings.h).
namespace client {

// Active whatever else is going on.
inline const bindings::Layer kWindowLayer("window", "Always available.");
// F1 always opens the menu too, whatever is bound here.
inline const bindings::Action kShowMenu(kWindowLayer, "show_menu", bindings::Kind::Button,
                                        {"pad:start"},
                                        "open or close the menu; F1 always works too");
inline const bindings::Action kTakeScreenshot(kWindowLayer, "take_screenshot",
                                              bindings::Kind::Button, {"key:f12"},
                                              "take a screenshot");

inline const bindings::Action kToggleFullscreen(kWindowLayer, "toggle_fullscreen",
                                                bindings::Kind::Button,
                                                {"key:f11", "key:left_alt+return"},
                                                "switch between full screen and a window");

inline const bindings::Layer kWorldLayer("world", "In the world.");
inline const bindings::Action kMove(kWorldLayer, "move", bindings::Kind::Direction,
                                    {"pad:left_stick", "keys:w,a,s,d", "keys:up,left,down,right"},
                                    "run");
inline const bindings::Action kLook(kWorldLayer, "look", bindings::Kind::Look,
                                    {"pad:right_stick", "mouse:right+motion"}, "turn the camera");
inline const bindings::Action kLookBehind(kWorldLayer, "look_behind", bindings::Kind::Button,
                                          {"pad:r3", "mouse:right (tap)"},
                                          "turn the camera behind the character");
inline const bindings::Action kZoomIn(kWorldLayer, "zoom_in", bindings::Kind::Button,
                                      {"mouse:wheel_up"}, "move the camera closer");
inline const bindings::Action kZoomOut(kWorldLayer, "zoom_out", bindings::Kind::Button,
                                       {"mouse:wheel_down"}, "move the camera further away");
inline const bindings::Action kJump(kWorldLayer, "jump", bindings::Kind::Button,
                                    {"pad:south", "key:space"}, "jump, or fly up");
inline const bindings::Action kUse(kWorldLayer, "use", bindings::Kind::Button,
                                   {"pad:west", "key:e"}, "use the object in front of you");
inline const bindings::Action kOpenInventory(kWorldLayer, "open_inventory", bindings::Kind::Button,
                                             {"pad:dpad_down", "key:i"}, "open the inventory");
inline const bindings::Action kDown(kWorldLayer, "down", bindings::Kind::Button,
                                    {"pad:east", "key:c"}, "fly down");
inline const bindings::Action kFly(kWorldLayer, "fly", bindings::Kind::Button,
                                   {"pad:north", "key:f"},
                                   "start or stop flying, if you are allowed to");
inline const bindings::Action kGoBack(kWorldLayer, "go_back", bindings::Kind::Button,
                                      {"pad:back", "key:r"},
                                      "go back to the start, if you are allowed to");
inline const bindings::Action kLeave(kWorldLayer, "leave", bindings::Kind::Button,
                                     {"pad:back (hold 1)", "key:backspace (hold 1)"},
                                     "leave the game while the others keep playing");
inline const bindings::Action kOpenMap(kWorldLayer, "open_map", bindings::Kind::Button,
                                       {"pad:dpad_up", "key:m"}, "open the map");

// Actions not bound here fall through to the world's bindings.
inline const bindings::Layer
    kMapLayer("map", "In the map. Actions without a binding here use the ones for the world.");
inline const bindings::Action kCloseMap(kMapLayer, "close_map", bindings::Kind::Button,
                                        {"pad:dpad_up", "key:m"}, "close the map");
inline const bindings::Action kMapLook(kMapLayer, "look", bindings::Kind::Look,
                                       {"pad:right_stick", "mouse:right+motion"}, "turn the map");
inline const bindings::Action kMapZoomIn(kMapLayer, "zoom_in", bindings::Kind::Button,
                                         {"mouse:wheel_up"}, "zoom in");
inline const bindings::Action kMapZoomOut(kMapLayer, "zoom_out", bindings::Kind::Button,
                                          {"mouse:wheel_down"}, "zoom out");

// The panel handles its own input (inventory_panel.luau).
inline const bindings::Layer kInventoryLayer("inventory", "In the inventory.");
inline const bindings::Action kCloseInventory(kInventoryLayer, "close_inventory",
                                              bindings::Kind::Button, {"key:i"},
                                              "close the inventory");

} // namespace client
