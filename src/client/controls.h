#pragma once

#include "bindings/bindings.h"

// The actions that the client itself carries out, and their default bindings. The game's own
// are added to kWorldLayer (client/game_actions.h).
namespace client {

// Active whatever else is going on.
inline const bindings::Layer kWindowLayer("window", "Always available.");
// F1 always opens the menu too, whatever is bound here.
inline const bindings::Action kToggleMenu(kWindowLayer, "toggle_menu", bindings::Kind::Button,
                                          {"pad:start", "key:escape"},
                                          "open or close the menu; F1 always works too");
inline const bindings::Action kTakeScreenshot(kWindowLayer, "take_screenshot",
                                              bindings::Kind::Button, {"key:f12"},
                                              "take a screenshot");

inline const bindings::Action kToggleFullscreen(kWindowLayer, "toggle_fullscreen",
                                                bindings::Kind::Button,
                                                {"key:f11", "key:left_alt+return"},
                                                "switch between full screen and a window");

inline const bindings::Layer kWorldLayer("world", "In the world.");
inline const bindings::Action kLook(kWorldLayer, "look", bindings::Kind::Look,
                                    {"pad:right_stick", "mouse:right+motion"},
                                    "turn the camera, also on the map");
inline const bindings::Action kResetCamera(kWorldLayer, "reset_camera", bindings::Kind::Button,
                                           {"pad:r3", "mouse:right (tap)"},
                                           "put the camera back behind the character");
inline const bindings::Action kZoomIn(kWorldLayer, "zoom_in", bindings::Kind::Button,
                                      {"mouse:wheel_up"}, "zoom in, also on the map");
inline const bindings::Action kZoomOut(kWorldLayer, "zoom_out", bindings::Kind::Button,
                                       {"mouse:wheel_down"}, "zoom out, also on the map");
inline const bindings::Action kLeave(kWorldLayer, "leave", bindings::Kind::Button,
                                     {"pad:back (hold 1)", "key:backspace (hold 1)"},
                                     "leave the game while the others keep playing");
inline const bindings::Action kToggleMap(kWorldLayer, "toggle_map", bindings::Kind::Button,
                                         {"pad:dpad_up", "key:m"}, "open or close the map");

// Goes before all others, but only while a window of the interface is open.
inline const bindings::Layer kMenuLayer("menus", "In menus and other windows.");
inline const bindings::Action kSelect(kMenuLayer, "select", bindings::Kind::Button,
                                      {
                                          "pad:south",
                                          "key:return",
                                          "key:space",
                                          "key:keypad_enter",
                                      },
                                      "select the highlighted item");
inline const bindings::Action kGoBack(kMenuLayer, "go_back", bindings::Kind::Button,
                                      {"pad:east", "key:escape"}, "go back one step");

} // namespace client
