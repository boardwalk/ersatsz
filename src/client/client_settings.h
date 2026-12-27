#pragma once

#include "settings/settings.h"

#include <cstdint>

// The settings of the window, the picture and the interface.
namespace client {

enum class DebugView : std::uint8_t { Off, Wireframe, Collisions };

extern const settings::Boolean kFullscreen;
extern const settings::Number kMaxFrameRate;
extern const settings::Number kRenderScale;
extern const settings::Number kSharpening;
extern const settings::Boolean kHdr;
extern const settings::Number kLandLevels;
extern const settings::Choice<DebugView> kDebugView;
extern const settings::Number kGameSpeed;
extern const settings::Boolean kMarkers;
extern const settings::Number kInterfaceScale;
extern const settings::Boolean kReadout;

} // namespace client
