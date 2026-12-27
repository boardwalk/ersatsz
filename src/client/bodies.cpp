#include "client/bodies.h"

#include "assets/assets.h"
#include "logging/logging.h"

#include <cmath>
#include <optional>
#include <ranges>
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

std::optional<std::size_t> Bodies::find_bone(const Known& known, const std::string& name) {
    const std::optional<std::size_t> bone = known.model->find_bone(name);
    if (!bone) {
        report_missing(known, name);
    }
    return bone;
}

void Bodies::report_missing(const Known& known, const std::string& name) {
    if (missing_.insert(name).second) {
        logging::log_error(kLog, "{} has no {}", known.look.file, name);
    }
}

animation::Playable Bodies::find_clips(const Known& known, const sim::Animation& animation) {
    const auto find = [&](const std::string& name) {
        const std::optional<std::size_t> clip = known.model->find_clip(name);
        if (!clip) {
            report_missing(known, name);
        }
        return clip;
    };
    animation::Playable playable{
        .clip = animation.clip.empty() ? std::nullopt : find(animation.clip),
        .from = animation.from,
        .speed = animation.speed,
        .once = animation.once,
        .at = animation.at,
        .above = animation.above.empty() ? std::nullopt : find_bone(known, animation.above),
        .fade = animation.fade.value_or(animation::kFadeSeconds),
        .paces = {},
    };
    playable.paces.reserve(animation.paces.size());
    for (const sim::Animation::Pace& pace : animation.paces) {
        playable.paces.push_back({.clip = find(pace.clip), .speed = pace.speed});
    }
    return playable;
}

void Bodies::update(sim::ObjectId id, const Looks& looks, float seconds,
                    timing::TickRate tick_rate) {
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
    if (is_other_model) {
        known.bones.clear();
        known.bones.reserve(known.look.attached.size());
        for (const sim::LookModel::Attached& attached : known.look.attached) {
            known.bones.push_back(find_bone(known, attached.bone));
        }
    }
    // Without an animation, the model stays as it is at rest.
    const std::vector<sim::Animation>* const animations = looks.find_animations(id);
    if (animations != nullptr && (is_other_model || known.animations != *animations)) {
        known.animations = *animations;
        known.playables.clear();
        known.playables.reserve(animations->size());
        for (const sim::Animation& animation : *animations) {
            known.playables.push_back(find_clips(known, animation));
        }
    }
    known.body.update(known.playables, *known.model, looks.find_speed(id),
                      known.look.height / known.model->get_height(), seconds,
                      static_cast<float>(tick_rate.get_seconds()));
}

void Bodies::forget_missing() {
    std::erase_if(known_, [](auto& each) { return !std::exchange(each.second.is_updated, false); });
}

void Bodies::add_instances(sim::ObjectId id, const render::Mat4& place, Frame frame,
                           render::MeshId cube, std::vector<render::Instance>& instances) const {
    const auto found = known_.find(id);
    if (found == known_.end()) {
        return;
    }
    const Known& known = found->second;
    const animation::Pose& pose =
        frame == Frame::Current ? known.body.get_pose() : known.body.get_previous_pose();
    const auto add = [&](const render::Mat4& transform, world::Vec3 color) {
        instances.push_back({
            .mesh = cube,
            .transform = place * transform,
            .color = {color.x, color.y, color.z},
        });
    };
    for (const render::Mat4& box : pose.boxes) {
        add(box, known.look.color);
    }
    for (auto&& [attached, bone] : std::views::zip(known.look.attached, known.bones)) {
        if (bone) {
            add(pose.bones[*bone] * make_box_transform(attached.box), attached.box.color);
        }
    }
}

} // namespace client
