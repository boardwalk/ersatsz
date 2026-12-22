#include "ease/ease.h"

#include <algorithm>
#include <cmath>

namespace ease {

float settle(float value, float target, float half_life, float seconds) {
    if (half_life <= 0.0F) {
        return target;
    }
    return target + ((value - target) * std::exp2(-seconds / half_life));
}

void Shortfall::reset() {
    pull_.reset(0.0F);
    short_ = 0.0F;
    soon_ = 0.0F;
}

float Shortfall::step(float wanted, float free, float ahead, float seconds, float coming_in,
                      float going_out) {
    const float goal = std::max(short_, soon_);
    pull_.step(goal, goal, goal > pull_.value ? coming_in : going_out, seconds);
    if (pull_.value < short_) {
        pull_.reset(short_);
    }
    short_ = std::max(0.0F, wanted - free);
    soon_ = std::max(0.0F, wanted - ahead);
    if (short_ > pull_.value) {
        pull_.reset(short_);
    }
    return wanted - std::max(0.0F, pull_.value);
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
    // The spring's rate: (1 + u) e^-u is a half at u = 1.6783..., so a
    // target that has stopped is half reached in a half life.
    const float rate = 1.6783469900166605F / half_life;
    // Following the target's straight line, it settles in behind it by
    // `lag`; what it is off from that dies away as (a + b t) e^(-rate t).
    const float lag = -2.0F * target_speed / rate;
    const float off = value - from - lag;
    const float slope = (speed - target_speed) + (off * rate);
    const float decay = std::exp(-rate * seconds);
    value = to + lag + (decay * (off + (slope * seconds)));
    speed = target_speed + (decay * ((speed - target_speed) - (rate * slope * seconds)));
}

} // namespace ease
