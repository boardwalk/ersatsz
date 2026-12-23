#pragma once

// Gradual change. The ease_in and ease_out functions shape a change with a
// fixed length: they take the progress and return the amount, both from 0 to
// 1. The others follow a target that may move. ease_toward() and Spring give
// slightly different results on different machines, so never use them in the
// simulation.
namespace ease {

constexpr float clamp(float t) {
    if (t < 0.0F) {
        return 0.0F;
    }
    return t > 1.0F ? 1.0F : t;
}

constexpr float ease_linearly(float t) {
    return clamp(t);
}

constexpr float ease_in(float t) {
    const float x = clamp(t);
    return x * x;
}
constexpr float ease_in_strongly(float t) {
    const float x = clamp(t);
    return x * x * x;
}

constexpr float ease_out(float t) {
    return 1.0F - ease_in(1.0F - t);
}
constexpr float ease_out_strongly(float t) {
    return 1.0F - ease_in_strongly(1.0F - t);
}

constexpr float ease_in_out(float t) {
    const float x = clamp(t);
    return x * x * (3.0F - (2.0F * x));
}
constexpr float ease_in_out_strongly(float t) {
    const float x = clamp(t);
    return x * x * x * ((x * ((6.0F * x) - 15.0F)) + 10.0F);
}

constexpr float mix(float from, float to, float amount) {
    return from + ((to - from) * amount);
}

// Never passes the target.
constexpr float move_toward(float value, float target, float step) {
    if (value < target) {
        return value + step < target ? value + step : target;
    }
    return value - step > target ? value - step : target;
}

// Halves the distance every `half_life` seconds, for any frame rate.
float ease_toward(float value, float target, float half_life, float seconds);

// Follows a target smoothly without overshooting. It keeps its speed, so a
// target that changes direction causes no jolt.
struct Spring {
    float value = 0.0F;
    // Per second.
    float speed = 0.0F;

    void reset(float to);

    // `from` and `to` are the target's values before and after the step.
    void step(float from, float to, float half_life, float seconds);
};

// Shortens the distance from a character to the camera, for example, when
// walls are in the way. Eases in before a wall is hit, and back out after.
class ReachLimiter {
public:
    void reset();

    // `free` is the distance to a wall now, and `ahead` the expected one
    // shortly. The last two are half lives.
    float update(float wanted, float free, float ahead, float seconds, float coming_in,
                 float going_out);

private:
    Spring shortening_;
    // The distances missing at the last update.
    float shortfall_ = 0.0F;
    float shortfall_ahead_ = 0.0F;
};

static_assert(ease_linearly(0.5F) == 0.5F && ease_linearly(-1.0F) == 0.0F &&
              ease_linearly(2.0F) == 1.0F);
static_assert(ease_in(0.0F) == 0.0F && ease_in(0.5F) == 0.25F && ease_in(1.0F) == 1.0F);
static_assert(ease_in_strongly(0.5F) == 0.125F && ease_out(0.5F) == 0.75F);
static_assert(ease_out_strongly(0.5F) == 0.875F && ease_out_strongly(1.0F) == 1.0F);
static_assert(ease_in_out(0.0F) == 0.0F && ease_in_out(0.5F) == 0.5F && ease_in_out(1.0F) == 1.0F);
static_assert(ease_in_out(0.25F) == 0.15625F && ease_in_out(0.25F) < 0.25F &&
              ease_in_out(0.75F) > 0.75F);
static_assert(ease_in_out_strongly(0.0F) == 0.0F && ease_in_out_strongly(0.5F) == 0.5F &&
              ease_in_out_strongly(1.0F) == 1.0F);
static_assert(ease_in_out_strongly(0.25F) < ease_in_out(0.25F));
static_assert(mix(2.0F, 6.0F, 0.25F) == 3.0F);
static_assert(move_toward(1.0F, 2.0F, 0.25F) == 1.25F && move_toward(1.0F, 2.0F, 5.0F) == 2.0F);
static_assert(move_toward(2.0F, 1.0F, 0.25F) == 1.75F && move_toward(2.0F, 1.0F, 5.0F) == 1.0F);

} // namespace ease
