#include "client/client_settings.h"

#include "land/land.h"

namespace client {

namespace {

const settings::Section kScreen("screen", "The window and the picture.");
const settings::Section kInterfaceSection("interface", "The interface drawn over the game.");
const settings::Section kDebug("debug", "For developers, to see what the game does.");

} // namespace

// A borderless window at the desktop's size, or a separate space on a Mac.
const settings::Boolean kFullscreen(kScreen, "fullscreen", true,
                                    "fill the screen instead of using a window");
const settings::Number kMaxFrameRate(kScreen, "max_frame_rate", 0.0F, 0.0F, 1000.0F,
                                     "the highest frame rate; 0 follows the screen");
const settings::Number
    kRenderScale(kScreen, "render_scale", 1.0F, 1.0F / 3.0F, 1.0F,
                 "the resolution of the world, as a share of the window's width\n"
                 "and height; FSR 3 scales it up, and the interface always has the\n"
                 "full resolution");
const settings::Number kSharpening(kScreen, "sharpening", 0.8F, 0.0F, 1.0F,
                                   "how much AMD's FSR 3 sharpens the world, from 0 to 1; 0 still\n"
                                   "sharpens a little");
const settings::Boolean kHdr(kScreen, "hdr", true,
                             "use HDR if the desktop has it on; false always uses 8-bit sRGB");
const settings::Number kLandLevels(kScreen, "land_levels", static_cast<float>(land::kLandLevels),
                                   1.0F, static_cast<float>(land::kMaxLandLevels),
                                   "how far the land is drawn: 1 is 384 m, and each step doubles\n"
                                   "it, so 11 is 393 km",
                                   settings::Reload::AtStart, settings::Digits::Whole);
const settings::Choice<DebugView>
    kDebugView(kDebug, "debug_view", DebugView::Off,
               {
                   {"off", DebugView::Off},
                   {"wireframe", DebugView::Wireframe},
                   {"collisions", DebugView::Collisions},
               },
               "draw something extra over the world, for debugging:\n"
               "wireframe is the edges of every triangle, and collisions\n"
               "the outlines of everything that collides");
const settings::Number kGameSpeed(kDebug, "game_speed", 1.0F, 0.0F, 1.0F,
                                  "how fast the game runs, for debugging: 0.1 is a tenth of the\n"
                                  "speed, and 0 is a pause; it does nothing in a game that others\n"
                                  "can join");
const settings::Boolean
    kMarkers(kDebug, "markers", false,
             "mark places that nothing else shows with a cross: purple where a\n"
             "portal leads, and red at an object that cannot be seen");
const settings::Number
    kInterfaceScale(kInterfaceSection, "scale", 1.0F, 0.5F, 3.0F,
                    "the size of the interface; 1 is the size the screen asks for");
// Drawn by the interface's main.luau.
const settings::Boolean kReadout(kDebug, "readout", false,
                                 "show the frame rate, the time for each frame and tick, and the\n"
                                 "character's position");

} // namespace client
