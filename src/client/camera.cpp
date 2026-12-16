#include "client/camera.h"

#include "settings/settings.h"

#include <algorithm>
#include <cmath>

namespace client {

namespace {

const settings::Section kSection("camera", "How the camera is turned and moved in and out.");
const settings::Number kMouseTurn(kSection, "mouse_turn", 0.005F, 0.0001F, 0.1F,
                                  "radians the camera turns for each pixel the mouse is dragged");
const settings::Number kStickTurn(kSection, "stick_turn", 2.5F, 0.1F, 20.0F,
                                  "radians a second the right stick turns the camera, pushed all\n"
                                  "the way");
const settings::Number kWheelStep(kSection, "wheel_step", 0.1F, 0.01F, 0.9F,
                                  "how much nearer or farther a notch of the wheel takes the\n"
                                  "camera, as a share of how far out it is");

} // namespace

render::Camera OrbitCamera::camera() const {
    const render::Vec3 offset(std::cos(pitch) * std::sin(yaw), std::sin(pitch),
                              std::cos(pitch) * std::cos(yaw));
    return {.position = target + (offset * distance), .target = target};
}

void OrbitCamera::turn(float yaw_by, float pitch_by) {
    yaw += yaw_by;
    pitch = std::clamp(pitch + pitch_by, 0.05F, 1.5F);
}

void OrbitCamera::push(float right, float up, float seconds) {
    turn(-right * kStickTurn.get() * seconds, -up * kStickTurn.get() * seconds);
}

void OrbitCamera::handle(const SDL_Event& event) {
    if (event.type == SDL_EVENT_MOUSE_MOTION && (event.motion.state & SDL_BUTTON_LMASK) != 0) {
        turn(-event.motion.xrel * kMouseTurn.get(), event.motion.yrel * kMouseTurn.get());
    } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
        distance =
            std::clamp(distance * std::pow(1.0F - kWheelStep.get(), event.wheel.y), 3.0F, farthest);
    }
}

} // namespace client
