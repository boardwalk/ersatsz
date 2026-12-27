#pragma once

#include "bindings/bindings.h"

#include <array>

// Every bindable action and its default bindings (bindings/bindings.h).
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
inline const bindings::Action kMove(kWorldLayer, "move", bindings::Kind::Direction,
                                    {"pad:left_stick", "keys:w,a,s,d", "keys:up,left,down,right"},
                                    "run");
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
inline const bindings::Action kJump(kWorldLayer, "jump", bindings::Kind::Button,
                                    {"pad:south", "key:space"}, "jump, or fly up");
inline const bindings::Action kSprint(kWorldLayer, "sprint", bindings::Kind::Button,
                                      {"pad:l3", "key:left_shift"},
                                      "sprint until you stop, or press it again");
inline const bindings::Action kUse(kWorldLayer, "use", bindings::Kind::Button,
                                   {"pad:west", "key:e"}, "use the object in front of you");
// The character's script decides what each slot does.
inline const bindings::Action kSlot1(kWorldLayer, "slot_1", bindings::Kind::Button,
                                     {"pad:r1", "key:1"}, "use the skill in slot 1");
inline const bindings::Action kSlot2(kWorldLayer, "slot_2", bindings::Kind::Button,
                                     {"pad:r2", "key:2"}, "use the skill in slot 2");
inline const bindings::Action kSlot3(kWorldLayer, "slot_3", bindings::Kind::Button,
                                     {"pad:l1", "key:3"}, "use the skill in slot 3");
inline const bindings::Action kSlot4(kWorldLayer, "slot_4", bindings::Kind::Button,
                                     {"pad:l2", "key:4"}, "use the skill in slot 4");
inline const bindings::Action kSlot5(kWorldLayer, "slot_5", bindings::Kind::Button, {"key:5"},
                                     "use the skill in slot 5");
inline const bindings::Action kSlot6(kWorldLayer, "slot_6", bindings::Kind::Button, {"key:6"},
                                     "use the skill in slot 6");
inline const bindings::Action kSlot7(kWorldLayer, "slot_7", bindings::Kind::Button, {"key:7"},
                                     "use the skill in slot 7");
inline const bindings::Action kSlot8(kWorldLayer, "slot_8", bindings::Kind::Button, {"key:8"},
                                     "use the skill in slot 8");
inline const bindings::Action kToggleInventory(kWorldLayer, "toggle_inventory",
                                               bindings::Kind::Button, {"pad:back", "key:i"},
                                               "open or close the inventory");
inline const bindings::Action kFlyDown(kWorldLayer, "fly_down", bindings::Kind::Button,
                                       {"pad:east", "key:c"}, "go lower while flying");
inline const bindings::Action kToggleFlying(kWorldLayer, "toggle_flying", bindings::Kind::Button,
                                            {"pad:north", "key:f"},
                                            "start or stop flying, if you are allowed to");
inline const bindings::Action kReturnToStart(kWorldLayer, "return_to_start", bindings::Kind::Button,
                                             {"key:r"},
                                             "return to the start, if you are allowed to");
inline const bindings::Action kLeave(kWorldLayer, "leave", bindings::Kind::Button,
                                     {"pad:back (hold 1)", "key:backspace (hold 1)"},
                                     "leave the game while the others keep playing");
inline const bindings::Action kToggleMap(kWorldLayer, "toggle_map", bindings::Kind::Button,
                                         {"pad:dpad_up", "key:m"}, "open or close the map");

// The buttons whose state goes to the simulation under the action's name,
// besides the push of kMove. The character's script reads them.
inline const std::array<const bindings::Action*, 12> kCharacterButtons = {
    &kJump,  &kSprint, &kFlyDown, &kUse,   &kSlot1, &kSlot2,
    &kSlot3, &kSlot4,  &kSlot5,   &kSlot6, &kSlot7, &kSlot8,
};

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
