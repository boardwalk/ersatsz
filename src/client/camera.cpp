#include "client/camera.h"

#include <algorithm>
#include <cmath>

namespace client {

render::Camera OrbitCamera::camera() const {
    const render::Vec3 offset(std::cos(pitch) * std::sin(yaw), std::sin(pitch),
                              std::cos(pitch) * std::cos(yaw));
    return {.position = target + (offset * distance), .target = target};
}

void OrbitCamera::turn(float yaw_by, float pitch_by) {
    yaw += yaw_by;
    pitch = std::clamp(pitch + pitch_by, 0.05F, 1.5F);
}

void OrbitCamera::handle(const SDL_Event& event) {
    if (event.type == SDL_EVENT_MOUSE_MOTION && (event.motion.state & SDL_BUTTON_LMASK) != 0) {
        turn(-event.motion.xrel * 0.005F, event.motion.yrel * 0.005F);
    } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
        distance = std::clamp(distance * std::pow(0.9F, event.wheel.y), 3.0F, farthest);
    }
}

} // namespace client
