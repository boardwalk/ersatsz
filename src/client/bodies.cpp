#include "client/bodies.h"

#include "assets/assets.h"
#include "logging/logging.h"

#include <cmath>
#include <optional>
#include <utility>

namespace client {

namespace {

const logging::Tag kLog("client.bodies");

} // namespace

const animation::Model* Bodies::load_model(const std::string& file) {
    const auto [found, is_new] = models_.try_emplace(file);
    if (is_new) {
        found->second = animation::Model::load(assets::find(file));
    }
    return found->second.get();
}

animation::Playable Bodies::find_clips(const Known& known) {
    const sim::Animation& animation = known.animation;
    const auto find = [&](const std::string& name) {
        const std::optional<std::size_t> clip = known.model->find_clip(name);
        if (!clip && missing_clips_.insert(name).second) {
            logging::log_error(kLog, "{} has no clip {}", known.look.file, name);
        }
        return clip;
    };
    animation::Playable playable{
        .clip = animation.clip.empty() ? std::nullopt : find(animation.clip),
        .from = animation.from,
        .once = animation.once,
        .paces = {},
    };
    playable.paces.reserve(animation.paces.size());
    for (const sim::Animation::Pace& pace : animation.paces) {
        playable.paces.push_back({.clip = find(pace.clip), .speed = pace.speed});
    }
    return playable;
}

void Bodies::update(sim::ObjectId id, const Looks& looks, const sim::CharacterView& character,
                    float seconds) {
    const sim::Look* const look = looks.find_look(id);
    if (look == nullptr || !look->model) {
        return;
    }
    Known& known = known_[id];
    known.is_updated = true;
    const bool is_other_model = known.look != *look->model;
    if (is_other_model) {
        known.look = *look->model;
        known.model = load_model(known.look.file);
    }
    if (known.model == nullptr) {
        return;
    }
    // Without an animation, the model stays as it is at rest.
    const sim::Animation* const animation = looks.find_animation(id);
    if (animation != nullptr && (is_other_model || known.animation != *animation)) {
        known.animation = *animation;
        known.playable = find_clips(known);
    }
    known.body.update(known.playable, *known.model,
                      std::hypot(character.velocity.x, character.velocity.z),
                      known.look.height / known.model->get_height(), seconds);
}

void Bodies::forget_missing() {
    std::erase_if(known_, [](auto& each) { return !std::exchange(each.second.is_updated, false); });
}

const animation::Body* Bodies::find(sim::ObjectId id) const {
    const auto found = known_.find(id);
    return found != known_.end() ? &found->second.body : nullptr;
}

} // namespace client
