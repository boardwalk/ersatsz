#pragma once

#include "client/client_fonts.h"
#include "client/stage.h"
#include "interface/facts.h"
#include "interface/host.h"
#include "interface/requests.h"
#include "render/scene.h"
#include "sim/ids.h"

#include <SDL3/SDL.h>

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace client {

// The interface that all players here share, and one for each player in their part of the
// window. Each runs its scripts by itself, so they share no state.
class Interfaces {
public:
    // Starts `entry`.luau in `folder` as the shared one. Players only get theirs beside
    // main.luau, because other scripts are samples.
    Interfaces(std::filesystem::path folder, std::string entry, ClientFonts& fonts);

    void reload();

    // Starts the interfaces of new players, and ends those of players who have left.
    void set_players(const std::vector<LocalPlayer>& players);

    // Draws the shared one over the others. `scale` is the size of a point in pixels.
    void draw(const interface::Facts& facts, Stage& stage, render::Extent size, float scale,
              std::vector<render::Quad>& overlay);

    // Offers an event to the shared one, and then to that of the player it came from.
    // Returns whether it was used. `source` is what it was made from.
    bool handle_event(const Stage& stage, const SDL_Event& source, interface::Event event);

    void send_to_all(const interface::Event& event);

    [[nodiscard]] bool is_text_wanted() const;
    // The same, but only for the player who an event came from.
    [[nodiscard]] bool is_text_wanted_from(const Stage& stage, const SDL_Event& source) const;

    [[nodiscard]] std::vector<interface::Request> take_requests();

private:
    struct Player {
        Player(LocalPlayer view_, const std::filesystem::path& folder, ClientFonts& fonts)
            : view(view_), host(folder, "player", fonts.fonts, fonts.sans, view_.character) {}

        LocalPlayer view;
        interface::Host host;
    };

    std::filesystem::path folder_;
    ClientFonts& fonts_;
    bool has_players_;
    interface::Host shared_;
    std::map<sim::ObjectId, Player> players_;
    // Of the window, in points.
    float width_ = 1.0F;
    float height_ = 1.0F;
};

} // namespace client
