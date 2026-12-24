#pragma once

#include "settings/settings.h"

// The settings of the window, the picture and the interface.
namespace client {

extern const settings::Boolean kFullscreen;
extern const settings::Number kMaxFrameRate;
extern const settings::Number kRenderScale;
extern const settings::Number kSharpening;
extern const settings::Boolean kHdr;
extern const settings::Number kLandLevels;
extern const settings::Boolean kWireframe;
extern const settings::Number kInterfaceScale;
extern const settings::Boolean kReadout;

} // namespace client
