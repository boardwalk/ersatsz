#include "ease/ease.h"

#include <algorithm>
#include <cmath>

namespace ease {

float ease_toward(float value, float target, float half_life, float seconds) {
    if (half_life <= 0.0F) {
        return target;
    }
    return target + ((value - target) * std::exp2(-seconds / half_life));
}

void ReachLimiter::reset() {
    shortening_.reset(0.0F);
    shortfall_ = 0.0F;
    shortfall_ahead_ = 0.0F;
}

float ReachLimiter::update(float wanted, float free, float ahead, float seconds, float coming_in,
                           float going_out) {
    const float goal = std::max(shortfall_, shortfall_ahead_);
    shortening_.step(goal, goal, goal > shortening_.value ? coming_in : going_out, seconds);
    if (shortening_.value < shortfall_) {
        shortening_.reset(shortfall_);
    }
    shortfall_ = std::max(0.0F, wanted - free);
    shortfall_ahead_ = std::max(0.0F, wanted - ahead);
    if (shortfall_ > shortening_.value) {
        shortening_.reset(shortfall_);
    }
    return wanted - std::max(0.0F, shortening_.value);
}

void Spring::reset(float to) {
    value = to;
    speed = 0.0F;
}

void Spring::step(float from, float to, float half_life, float seconds) {
    if (seconds <= 0.0F) {
        return;
    }
    const float target_speed = (to - from) / seconds;
    if (half_life <= 0.0F) {
        value = to;
        speed = target_speed;
        return;
    }
    // Solves (1 + u) e^-u = 1/2, so half the distance is covered in one half
    // life.
    const float rate = 1.6783469900166605F / half_life;
    // Exact for a target that moves at a steady speed.
    const float lag = -2.0F * target_speed / rate;
    const float off = value - from - lag;
    const float slope = (speed - target_speed) + (off * rate);
    const float decay = std::exp(-rate * seconds);
    value = to + lag + (decay * (off + (slope * seconds)));
    speed = target_speed + (decay * ((speed - target_speed) - (rate * slope * seconds)));
}

} // namespace ease
