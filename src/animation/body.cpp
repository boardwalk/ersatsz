#include "animation/body.h"

#include "ease/ease.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace animation {

namespace {

// Is it the same thing going on? A clip that went back is not.
bool is_going_on(const Playable& playing, const Playable& wanted) {
    return playing.clip == wanted.clip && playing.from == wanted.from &&
           playing.speed == wanted.speed && playing.once == wanted.once &&
           playing.above == wanted.above && playing.paces == wanted.paces &&
           playing.at.has_value() == wanted.at.has_value() &&
           playing.at.value_or(0.0F) <= wanted.at.value_or(0.0F);
}

} // namespace

void Body::update(std::span<const Playable> wanted, const Model& model, float speed, float scale,
                  float seconds, float tick_seconds) {
    tracks_.resize(std::max(tracks_.size(), wanted.size()));
    for (std::size_t i = 0; i < tracks_.size(); ++i) {
        Track& track = tracks_[i];
        advance_parts(track, seconds);
        track.is_ending = i >= wanted.size();
        if (!track.is_ending) {
            start(track, wanted[i], model, tick_seconds);
        }
        move_weights(track, seconds);
        if (!track.is_ending) {
            advance_steps(track.parts.back(), model, speed / scale, seconds);
        }
    }
    previous_pose_ = std::exchange(pose_, model.compute_pose(choose_layers(model), scale));
    if (previous_pose_.boxes.empty()) {
        previous_pose_ = pose_;
    }
}

void Body::advance_parts(Track& track, float seconds) {
    for (Part& part : track.parts) {
        part.seconds = part.playable.at
                           ? ease::move_toward(part.seconds, *part.playable.at, part.rate * seconds)
                           : part.seconds + (part.playable.speed * seconds);
    }
}

void Body::start(Track& track, const Playable& wanted, const Model& model,
                 float tick_seconds) const {
    std::vector<Part>& parts = track.parts;
    if (!parts.empty() && is_going_on(parts.back().playable, wanted)) {
        Part& part = parts.back();
        if (part.playable.at != wanted.at) {
            part.playable.at = wanted.at;
            part.rate = (wanted.at.value_or(0.0F) - part.seconds) / tick_seconds;
        }
        return;
    }
    // Go on with a loop that has not faded out yet.
    const auto fading = std::ranges::find_if(
        parts, [&](const Part& part) { return is_going_on(part.playable, wanted); });
    if (fading != parts.end() && !wanted.once && !wanted.at) {
        std::rotate(fading, fading + 1, parts.end());
        return;
    }
    // A new body does not fade in, and is at the end of a clip that plays once.
    const bool is_new = pose_.boxes.empty();
    const bool is_over = is_new && wanted.once && wanted.clip;
    const float at = wanted.at.value_or(wanted.from);
    // One that is told where to be comes from a tick earlier, or it would stand still
    // until the next tick.
    const float start = wanted.at && !is_new ? std::max(at - tick_seconds, 0.0F) : at;
    parts.push_back({
        .playable = wanted,
        .seconds = is_over ? model.get_clip_seconds(*wanted.clip) : start,
        .rate = (at - start) / tick_seconds,
        .weight = is_new ? 1.0F : 0.0F,
    });
}

void Body::move_weights(Track& track, float seconds) {
    std::vector<Part>& parts = track.parts;
    if (parts.empty()) {
        return;
    }
    if (track.is_ending) {
        float before = 0.0F;
        for (const Part& part : parts) {
            before += part.weight;
        }
        const float after = ease::move_toward(before, 0.0F, seconds / kFadeSeconds);
        for (Part& part : parts) {
            part.weight *= before > 0.0F ? after / before : 0.0F;
        }
        if (after == 0.0F) {
            parts.clear();
        }
        return;
    }
    const float before = parts.back().weight;
    const float after = ease::move_toward(before, 1.0F, seconds / parts.back().playable.fade);
    // The others keep their shares of the rest.
    const float kept = before < 1.0F ? (1.0F - after) / (1.0F - before) : 0.0F;
    for (Part& part : parts) {
        part.weight *= kept;
    }
    parts.back().weight = after;
    if (after == 1.0F) {
        parts.erase(parts.begin(), parts.end() - 1);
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
    const auto add = [&](std::size_t track, const Part& part, std::optional<std::size_t> clip,
                         float seconds, float weight) {
        if (clip && weight > 0.0F) {
            layers.push_back({
                .clip = *clip,
                .seconds = seconds,
                .track = track,
                .weight = weight,
                .above = part.playable.above,
            });
        }
    };
    const auto add_pace = [&](std::size_t track, const Part& part, std::size_t pace, float share) {
        const std::optional<std::size_t> clip = part.playable.paces[pace].clip;
        const float length = clip ? model.get_clip_seconds(*clip) : 0.0F;
        add(track, part, clip, step_phase_ * length, part.weight * share);
    };
    for (std::size_t track = 0; track < tracks_.size(); ++track) {
        for (const Part& part : tracks_[track].parts) {
            const Playable& playable = part.playable;
            if (!playable.paces.empty()) {
                add_pace(track, part, part.slower, 1.0F - part.to_faster);
                add_pace(track, part, part.faster, part.to_faster);
            } else if (playable.clip) {
                const float length = model.get_clip_seconds(*playable.clip);
                const bool stays = playable.once || playable.at;
                add(track, part, playable.clip,
                    stays ? std::min(part.seconds, length) : std::fmod(part.seconds, length),
                    part.weight);
            }
        }
    }
    return layers;
}

} // namespace animation
