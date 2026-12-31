#include "client/interfaces.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace client {

namespace {

// Rounded like the renderer's panes.
interface::Area find_area(const interface::Area& share, float width, float height) {
    const float left = std::round(share.left * width);
    const float top = std::round(share.top * height);
    return {
        .left = left,
        .top = top,
        .width = std::round((share.left + share.width) * width) - left,
        .height = std::round((share.top + share.height) * height) - top,
    };
}

} // namespace

Interfaces::Interfaces(std::filesystem::path folder, std::string entry, ClientFonts& fonts)
    : folder_(std::move(folder)), fonts_(fonts), has_players_(entry == "main"),
      shared_(folder_, std::move(entry), fonts.fonts, fonts.sans) {}

void Interfaces::reload() {
    shared_.reload();
    for (auto& [character, player] : players_) {
        player.host.reload();
    }
}

void Interfaces::set_players(const std::vector<LocalPlayer>& players) {
    if (!has_players_) {
        return;
    }
    std::erase_if(players_, [&](const auto& each) {
        return !std::ranges::contains(players, each.first, &LocalPlayer::character);
    });
    for (const LocalPlayer& view : players) {
        if (const auto known = players_.find(view.character); known != players_.end()) {
            known->second.view = view;
            continue;
        }
        players_.try_emplace(view.character, view, folder_, fonts_);
    }
}

void Interfaces::draw(const interface::Facts& facts, Stage& stage, render::Extent size, float scale,
                      std::vector<render::Quad>& overlay) {
    const auto width = static_cast<float>(size.width);
    const auto height = static_cast<float>(size.height);
    width_ = width / scale;
    height_ = height / scale;
    std::vector<interface::StyledObject> styled;
    for (auto& [character, player] : players_) {
        interface::PlayerFacts own = player.view.facts;
        own.seconds = facts.seconds;
        player.host.draw(own, stage, find_area(player.view.share, width, height), scale, overlay);
        styled.append_range(player.host.get_styled_objects());
    }
    shared_.draw(facts, stage, {.left = 0.0F, .top = 0.0F, .width = width, .height = height}, scale,
                 overlay);
    stage.set_styled_objects(styled);
}

bool Interfaces::handle_event(const Stage& stage, const SDL_Event& source, interface::Event event) {
    const bool used = stage.can_shared_interface_take(source) && shared_.handle_event(event);
    // Either may have had the press, so both get the release.
    if (used && !event.kind.ends_with("_up")) {
        return true;
    }
    const auto found = players_.find(stage.find_character(source));
    if (found == players_.end()) {
        return used;
    }
    Player& player = found->second;
    if (event.kind.starts_with("mouse_")) {
        event.x -= player.view.share.left * width_;
        event.y -= player.view.share.top * height_;
    }
    return player.host.handle_event(event) || used;
}

void Interfaces::send_to_all(const interface::Event& event) {
    shared_.handle_event(event);
    for (auto& [character, player] : players_) {
        player.host.handle_event(event);
    }
}

bool Interfaces::is_text_wanted() const {
    return shared_.is_text_wanted() || std::ranges::any_of(players_, [](const auto& each) {
               return each.second.host.is_text_wanted();
           });
}

bool Interfaces::is_text_wanted_from(const Stage& stage, const SDL_Event& source) const {
    const auto found = players_.find(stage.find_character(source));
    return shared_.is_text_wanted() ||
           (found != players_.end() && found->second.host.is_text_wanted());
}

std::vector<interface::Request> Interfaces::take_requests() {
    std::vector<interface::Request> requests = shared_.take_requests();
    for (auto& [character, player] : players_) {
        requests.append_range(player.host.take_requests());
    }
    return requests;
}

} // namespace client
