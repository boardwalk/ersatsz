#include "client/bodies.h"

#include "assets/assets.h"
#include "logging/logging.h"

#include <cmath>
#include <optional>
#include <utility>

namespace client {

namespace {

const logging::Tag kLog("client.bodies");

animation::Clips find_clips(const sim::LookModel& look, const animation::Model& model) {
    const auto find = [&](const std::string& name) {
        const std::optional<std::size_t> clip = model.find_clip(name);
        if (!clip) {
            logging::log_error(kLog, "{} has no clip {}", look.file, name);
        }
        return clip;
    };
    animation::Clips clips{
        .stand = find(look.stand),
        .jump = find(look.jump),
        .jump_start = look.jump_start,
        .fall = find(look.fall),
        .paces = {},
    };
    clips.paces.reserve(look.paces.size());
    for (const sim::LookModel::Pace& pace : look.paces) {
        clips.paces.push_back({.clip = find(pace.clip), .speed = pace.speed});
    }
    return clips;
}

} // namespace

const animation::Model* Bodies::load_model(const std::string& file) {
    const auto [found, is_new] = models_.try_emplace(file);
    if (is_new) {
        found->second = animation::Model::load(assets::find(file));
    }
    return found->second.get();
}

void Bodies::update(sim::ObjectId id, const sim::Look* look, const sim::CharacterView& character,
                    float seconds) {
    if (look == nullptr || !look->model) {
        return;
    }
    const auto [found, is_new] = known_.try_emplace(id);
    Known& known = found->second;
    if (is_new || known.look != *look->model) {
        known.look = *look->model;
        known.model = load_model(known.look.file);
        known.clips =
            known.model != nullptr ? find_clips(known.look, *known.model) : animation::Clips();
    }
    known.is_updated = true;
    if (known.model == nullptr) {
        return;
    }
    const animation::Movement movement{
        .speed = std::hypot(character.velocity.x, character.velocity.z),
        .rise = character.velocity.y,
        .on_ground = character.on_ground,
    };
    known.body.update(known.clips, *known.model, movement,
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
