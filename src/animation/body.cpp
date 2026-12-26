#include "animation/body.h"

#include "ease/ease.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace animation {

namespace {

constexpr float kFadeSeconds = 0.12F;
// Slower than this, it stands.
constexpr float kStandSpeed = 0.2F;
// Rising faster than this off the ground is a jump.
constexpr float kJumpRise = 6.0F;
// Steps and bumps shorter than this do not count as a fall.
constexpr float kFallDelay = 0.12F;

} // namespace

void Body::update(const Clips& clips, const Model& model, const Movement& movement, float scale,
                  float seconds) {
    const Action action = choose_action(clips, model, movement, seconds);
    move_weights(action, seconds);
    advance_steps(clips, model, movement.speed / scale, seconds);
    previous_boxes_ =
        std::exchange(boxes_, model.compute_boxes(choose_layers(clips, model), scale));
    if (previous_boxes_.empty()) {
        previous_boxes_ = boxes_;
    }
}

Body::Action Body::choose_action(const Clips& clips, const Model& model, const Movement& movement,
                                 float seconds) {
    const float last_rise = std::exchange(last_rise_, movement.rise);
    if (movement.on_ground) {
        air_seconds_ = 0.0F;
        return movement.speed > kStandSpeed ? kStep : kStand;
    }
    air_seconds_ += seconds;
    if (movement.rise > kJumpRise && last_rise <= kJumpRise) {
        seconds_[kJump] = clips.jump_start;
        return kJump;
    }
    if (action_ == kJump && clips.jump && seconds_[kJump] < model.get_clip_seconds(*clips.jump)) {
        return kJump;
    }
    return action_ == kJump || air_seconds_ > kFallDelay ? kFall : action_;
}

void Body::move_weights(Action action, float seconds) {
    for (float& each : seconds_) {
        each += seconds;
    }
    if (action != kJump && weights_.at(action) == 0.0F) {
        seconds_.at(action) = 0.0F;
    }
    action_ = action;
    const float before = weights_.at(action);
    const float after = ease::move_toward(before, 1.0F, seconds / kFadeSeconds);
    // The others keep their shares of the rest.
    const float kept = before < 1.0F ? (1.0F - after) / (1.0F - before) : 0.0F;
    for (float& weight : weights_) {
        weight *= kept;
    }
    weights_.at(action) = after;
}

// Moves the feet as fast as the body, so they do not slide.
void Body::advance_steps(const Clips& clips, const Model& model, float speed, float seconds) {
    const std::vector<Clips::Pace>& paces = clips.paces;
    if (paces.empty() || action_ != kStep) {
        return;
    }
    const auto faster =
        std::ranges::find_if(paces, [&](const Clips::Pace& pace) { return pace.speed > speed; });
    const auto after = static_cast<std::size_t>(faster - paces.begin());
    faster_pace_ = std::min(after, paces.size() - 1);
    slower_pace_ = after > 0 ? after - 1 : 0;
    const Clips::Pace& slow = paces[slower_pace_];
    const Clips::Pace& fast = paces[faster_pace_];
    to_faster_ =
        faster_pace_ != slower_pace_ ? (speed - slow.speed) / (fast.speed - slow.speed) : 0.0F;
    const auto measure_stride = [&](const Clips::Pace& pace) {
        return pace.clip ? pace.speed * model.get_clip_seconds(*pace.clip) : 0.0F;
    };
    const float stride = ease::mix(measure_stride(slow), measure_stride(fast), to_faster_);
    if (stride > 0.0F) {
        step_phase_ += speed * seconds / stride;
        step_phase_ -= std::floor(step_phase_);
    }
}

std::vector<Layer> Body::choose_layers(const Clips& clips, const Model& model) const {
    std::vector<Layer> layers;
    const auto add = [&](std::optional<std::size_t> clip, float seconds, float weight) {
        if (clip && weight > 0.0F) {
            layers.push_back({.clip = *clip, .seconds = seconds, .weight = weight});
        }
    };
    const auto add_loop = [&](std::optional<std::size_t> clip, Action action) {
        if (clip) {
            add(clip, std::fmod(seconds_.at(action), model.get_clip_seconds(*clip)),
                weights_.at(action));
        }
    };
    add_loop(clips.stand, kStand);
    add_loop(clips.fall, kFall);
    if (clips.jump) {
        add(clips.jump, std::min(seconds_[kJump], model.get_clip_seconds(*clips.jump)),
            weights_[kJump]);
    }
    const auto add_pace = [&](std::size_t number, float share) {
        const Clips::Pace& pace = clips.paces[number];
        if (pace.clip) {
            add(pace.clip, step_phase_ * model.get_clip_seconds(*pace.clip),
                weights_[kStep] * share);
        }
    };
    if (!clips.paces.empty()) {
        add_pace(slower_pace_, 1.0F - to_faster_);
        add_pace(faster_pace_, to_faster_);
    }
    return layers;
}

} // namespace animation
