#pragma once

#include "render/scene.h"

#include <SDL3/SDL.h>

namespace client {

// A camera that circles a point, looking at it.
struct OrbitCamera {
    render::Vec3 target{0.0F, 1.0F, 0.0F};
    float yaw = 0.6F;   // radians around the vertical axis
    float pitch = 0.7F; // radians above the horizon
    float distance = 34.0F;
    // The furthest out the wheel takes it.
    float farthest = 120.0F;

    [[nodiscard]] render::Camera camera() const;

    // Turns by this much, staying above the horizon and short of straight down.
    void turn(float yaw_by, float pitch_by);

    // Dragging with the left mouse button turns the camera; the wheel moves it
    // in and out.
    void handle(const SDL_Event& event);
};

} // namespace client
