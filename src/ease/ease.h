#pragma once

// Ways to make a change gradual.
//
// There are two kinds here. A curve turns how far along a change is, from 0
// at its start to 1 at its end, into how much of it has happened, also from 0
// to 1: it gives a change with a known length its shape. A follower moves a
// value a step closer to wherever it is meant to be, for a change with no
// fixed end.
//
// The curves, mix and toward use nothing but adding and multiplying, so they
// give the same answer on every machine. settle does not: keep it out of the
// simulation.
namespace ease {

// Keeps a value from 0 to 1.
constexpr float clamped(float t) {
    if (t < 0.0F) {
        return 0.0F;
    }
    return t > 1.0F ? 1.0F : t;
}

// Curves. Each takes how far along a change is and gives how much of it has
// happened. Outside 0 to 1 they stay at 0 or at 1.

// At an even pace.
constexpr float even(float t) {
    return clamped(t);
}

// Slow to start, then quicker and quicker. slower_start lingers longer.
constexpr float slow_start(float t) {
    const float x = clamped(t);
    return x * x;
}
constexpr float slower_start(float t) {
    const float x = clamped(t);
    return x * x * x;
}

// Quick to start, then slower and slower into the end.
constexpr float slow_end(float t) {
    return 1.0F - slow_start(1.0F - t);
}
constexpr float slower_end(float t) {
    return 1.0F - slower_start(1.0F - t);
}

// Slow at both ends and quickest in the middle. slower_ends is gentler still
// at the ends, with no jolt in how fast it speeds up.
constexpr float slow_ends(float t) {
    const float x = clamped(t);
    return x * x * (3.0F - (2.0F * x));
}
constexpr float slower_ends(float t) {
    const float x = clamped(t);
    return x * x * x * ((x * ((6.0F * x) - 15.0F)) + 10.0F);
}

// The value that much of the way from one value to another.
constexpr float mix(float from, float to, float amount) {
    return from + ((to - from) * amount);
}

// Followers.

// Moves a value towards a target by no more than `step`, without passing it.
constexpr float toward(float value, float target, float step) {
    if (value < target) {
        return value + step < target ? value + step : target;
    }
    return value - step > target ? value - step : target;
}

// Moves a value towards a target so that the distance left halves every
// `half_life` seconds: quick while far away, gentle on arrival, and the same
// however the time is cut into steps. A half life of nothing arrives at once.
float settle(float value, float target, float half_life, float seconds);

// A value that follows a target as a spring does that is just stiff enough
// not to overshoot: it sets off gently, closes quickly and comes in without a
// bump, and keeps the speed it has from one step to the next, so that a
// target that changes course does not jolt it. How quick it is is its half
// life: the time it takes to close half the distance to a target that has
// stopped.
//
// Each step is worked out exactly, the target taken to move in a straight
// line from where it was to where it is over the step, so that the value goes
// the same way however the time is cut into steps even while the target
// moves, which settle does only for a target that stays put. Following a
// target moving steadily, it trails it by 1.19 times the distance the target
// goes in a half life.
struct Spring {
    float value = 0.0F;
    // How fast the value is changing, a second.
    float speed = 0.0F;

    // Puts it at `to`, still.
    void reset(float to);

    // Moves it on by `seconds`, the target having gone from `from` to `to`
    // over them. A half life of nothing arrives at once.
    void step(float from, float to, float half_life, float seconds);
};

// How far something goes out along a line, from a start that may move, when
// walls may stop it short of where it is asked to be: as a camera behind a
// character. A wall it is heading for takes it in by one spring, so that it
// is coming in already when the wall cuts in; a wall that cuts in all the
// same takes it in at once, so that it is never through one; what they took
// is given back by another spring as they let go, only as far as the wall
// ahead allows. The walls one step saw hold over the next. Kept as how far
// short it is held, not how far out it is, so that with nothing in the way
// it is exactly where it was asked to be however its start moves. From bzr's
// camera_rig::Reach.
class Shortfall {
public:
    // Nothing held back.
    void reset();

    // How far out it goes now, `seconds` on: asked to go `wanted`, the walls
    // letting it go `free` now and `ahead` a moment from now. Taken in by a
    // spring of half life `coming_in`, let out by one of `going_out`.
    float step(float wanted, float free, float ahead, float seconds, float coming_in,
               float going_out);

private:
    Spring pull_;
    // How far short of where it was asked a wall held it at the last step,
    // and how far short the wall ahead would.
    float short_ = 0.0F;
    float soon_ = 0.0F;
};

static_assert(even(0.5F) == 0.5F && even(-1.0F) == 0.0F && even(2.0F) == 1.0F);
static_assert(slow_start(0.0F) == 0.0F && slow_start(0.5F) == 0.25F && slow_start(1.0F) == 1.0F);
static_assert(slower_start(0.5F) == 0.125F && slow_end(0.5F) == 0.75F);
static_assert(slower_end(0.5F) == 0.875F && slower_end(1.0F) == 1.0F);
static_assert(slow_ends(0.0F) == 0.0F && slow_ends(0.5F) == 0.5F && slow_ends(1.0F) == 1.0F);
static_assert(slow_ends(0.25F) == 0.15625F && slow_ends(0.25F) < 0.25F && slow_ends(0.75F) > 0.75F);
static_assert(slower_ends(0.0F) == 0.0F && slower_ends(0.5F) == 0.5F && slower_ends(1.0F) == 1.0F);
static_assert(slower_ends(0.25F) < slow_ends(0.25F));
static_assert(mix(2.0F, 6.0F, 0.25F) == 3.0F);
static_assert(toward(1.0F, 2.0F, 0.25F) == 1.25F && toward(1.0F, 2.0F, 5.0F) == 2.0F);
static_assert(toward(2.0F, 1.0F, 0.25F) == 1.75F && toward(2.0F, 1.0F, 5.0F) == 1.0F);

} // namespace ease
