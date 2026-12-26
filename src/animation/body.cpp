#include "animation/body.h"

#include "ease/ease.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace animation {

namespace {

constexpr float kFadeSeconds = 0.12F;

} // namespace

void Body::update(const Playable& wanted, const Model& model, float speed, float scale,
                  float seconds) {
    for (Part& part : parts_) {
        part.seconds += seconds;
    }
    start(wanted);
    move_weights(seconds);
    advance_steps(parts_.back(), model, speed / scale, seconds);
    previous_boxes_ = std::exchange(boxes_, model.compute_boxes(choose_layers(model), scale));
    if (previous_boxes_.empty()) {
        previous_boxes_ = boxes_;
    }
}

void Body::start(const Playable& wanted) {
    if (!parts_.empty() && parts_.back().playable == wanted) {
        return;
    }
    // Go on with a loop that has not faded out yet.
    const auto fading = std::ranges::find(parts_, wanted, &Part::playable);
    if (fading != parts_.end() && !wanted.once) {
        std::rotate(fading, fading + 1, parts_.end());
        return;
    }
    parts_.push_back({
        .playable = wanted,
        .seconds = wanted.from,
        .weight = parts_.empty() ? 1.0F : 0.0F,
    });
}

void Body::move_weights(float seconds) {
    const float before = parts_.back().weight;
    const float after = ease::move_toward(before, 1.0F, seconds / kFadeSeconds);
    // The others keep their shares of the rest.
    const float kept = before < 1.0F ? (1.0F - after) / (1.0F - before) : 0.0F;
    for (Part& part : parts_) {
        part.weight *= kept;
    }
    parts_.back().weight = after;
    if (after == 1.0F) {
        parts_.erase(parts_.begin(), parts_.end() - 1);
    }
}

// Moves the feet as fast as the body, so they do not slide.
void Body::advance_steps(Part& part, const Model& model, float speed, float seconds) {
    const std::vector<Playable::Pace>& paces = part.playable.paces;
    if (paces.empty()) {
        return;
    }
    const auto faster =
        std::ranges::find_if(paces, [&](const Playable::Pace& pace) { return pace.speed > speed; });
    const auto after = static_cast<std::size_t>(faster - paces.begin());
    part.faster = std::min(after, paces.size() - 1);
    part.slower = after > 0 ? after - 1 : 0;
    const Playable::Pace& slow = paces[part.slower];
    const Playable::Pace& fast = paces[part.faster];
    part.to_faster =
        part.faster != part.slower ? (speed - slow.speed) / (fast.speed - slow.speed) : 0.0F;
    const auto measure_stride = [&](const Playable::Pace& pace) {
        return pace.clip ? pace.speed * model.get_clip_seconds(*pace.clip) : 0.0F;
    };
    const float stride = ease::mix(measure_stride(slow), measure_stride(fast), part.to_faster);
    if (stride > 0.0F) {
        step_phase_ += speed * seconds / stride;
        step_phase_ -= std::floor(step_phase_);
    }
}

std::vector<Layer> Body::choose_layers(const Model& model) const {
    std::vector<Layer> layers;
    const auto add = [&](std::size_t clip, float seconds, float weight) {
        if (weight > 0.0F) {
            layers.push_back({.clip = clip, .seconds = seconds, .weight = weight});
        }
    };
    const auto add_pace = [&](const Playable::Pace& pace, float weight) {
        if (pace.clip) {
            add(*pace.clip, step_phase_ * model.get_clip_seconds(*pace.clip), weight);
        }
    };
    for (const Part& part : parts_) {
        const Playable& playable = part.playable;
        if (!playable.paces.empty()) {
            add_pace(playable.paces[part.slower], part.weight * (1.0F - part.to_faster));
            add_pace(playable.paces[part.faster], part.weight * part.to_faster);
        } else if (playable.clip) {
            const float length = model.get_clip_seconds(*playable.clip);
            add(*playable.clip,
                playable.once ? std::min(part.seconds, length) : std::fmod(part.seconds, length),
                part.weight);
        }
    }
    return layers;
}

} // namespace animation
